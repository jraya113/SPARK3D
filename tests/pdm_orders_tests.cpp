// Change orders of the PDM vault, and the record about releases.
#include "database.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>

using namespace spark3d::services::pdm;
namespace fs = std::filesystem;

namespace {

template <typename Run>
std::string ErrorOf(Run&& run) {
    try {
        run();
    } catch (const VaultError& error) {
        return error.what();
    }
    return {};
}

#define EXPECT_REFUSED(expression, part)                                            \
    do {                                                                            \
        const std::string reason = ErrorOf([&] { static_cast<void>(expression); }); \
        EXPECT_FALSE(reason.empty());                                               \
        EXPECT_NE(reason.find(part), std::string::npos) << reason;                  \
    } while (false)

class OrdersTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Place(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
    }
    fs::path Place() const { return fs::path(folder.path().toStdU16String()) / "vault"; }

    /// Checks in a file, or a new version of it, that holds one of each of `uses`.
    Id Store(const std::string& path, const std::vector<std::string>& uses = {}, Id file = 0) {
        const QByteArray text = QByteArray::fromStdString(path + std::to_string(++number));
        CommitItem item;
        item.file = file;
        item.path = path;
        item.uses = uses;
        item.content = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / std::to_string(number);
        QFile out(QString::fromStdU16String(upload.u16string()));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        out.close();
        vault->AcceptContent(upload, item.content);
        if (file != 0) {
            item.baseVersion = Get(file).version;
            vault->CheckOut(editor, {file}, "PC");
        }
        return vault->CommitFiles(editor, {{item}, "Stored", false, "PC"}).front();
    }
    FileInfo Get(Id file) const { return vault->Files({file}).at(0); }
    void Release(const std::vector<Id>& files) { vault->SetState(approver, files, State::Released, "First release"); }
    Id Order(const std::vector<Id>& files, OrderAction action = OrderAction::Release) {
        const Id order = vault->AddOrder(editor, "Stronger wheel", "It broke");
        if (!files.empty()) {
            vault->AddToOrder(editor, order, files, action);
        }
        return order;
    }
    void Move(Id order, OrderState to) { vault->MoveOrder(approver, order, to, "Fine"); }
    Effect EffectOn(Id order, Id file) const {
        for (const auto& line : vault->Order(order).impact) {
            if (line.file == file) {
                return line.effect;
            }
        }
        ADD_FAILURE() << "not affected";
        return Effect::Blocks;
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    int number = 0;
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User approver{"Ann", Role::Approver};
};

TEST_F(OrdersTest, ReleasesFilesTogether) {
    const Id wheel = Store("wheel.SPARK");
    const Id axle = Store("axle.SPARKS", {"wheel.SPARK"});
    const Id order = Order({wheel, axle});
    EXPECT_REFUSED(vault->SetState(approver, {wheel}, State::Released, {}), "in change order 1");
    EXPECT_REFUSED(vault->DeleteFiles(editor, {axle}), "in change order 1");
    EXPECT_REFUSED(Order({wheel}), "in change order 1");
    EXPECT_REFUSED(Move(order, OrderState::Released), "is Draft and cannot become Released");

    vault->MoveOrder(editor, order, OrderState::InReview, {});
    EXPECT_EQ(Get(wheel).state, State::InReview);
    EXPECT_REFUSED(vault->CheckOut(editor, {wheel}, "PC"), "In Review");
    EXPECT_REFUSED(vault->MoveOrder(editor, order, OrderState::Approved, {}), "needs the role");
    EXPECT_REFUSED(vault->TakeFromOrder(editor, order, {wheel}), "Only a draft");
    Move(order, OrderState::Approved);
    Move(order, OrderState::Released);
    EXPECT_EQ(Get(wheel).state, State::Released);
    EXPECT_EQ(Get(axle).state, State::Released);

    const auto details = vault->Order(order);
    EXPECT_EQ(details.order.state, OrderState::Released);
    ASSERT_EQ(details.files.size(), 2U);
    EXPECT_EQ(details.files[1].path, "wheel.SPARK");
    EXPECT_EQ(details.files[1].before, 0);
    EXPECT_EQ(details.files[1].version, 1);
    ASSERT_EQ(details.record.size(), 5U);
    EXPECT_EQ(details.record.back().user, "Ann");
    EXPECT_EQ(details.record.back().reason, "Fine");
    EXPECT_NE(details.record.back().files.find("wheel.SPARK: nothing to version 1 (revision A)"), std::string::npos) << details.record.back().files;
    EXPECT_TRUE(details.isIntact);
}

TEST_F(OrdersTest, ShowsWhatAChangeReaches) {
    const Id wheel = Store("wheel.SPARK");
    const Id axle = Store("axle.SPARKS", {"wheel.SPARK"});
    const Id car = Store("car.SPARKS", {"axle.SPARKS"});
    const Id cart = Store("cart.SPARKS", {"wheel.SPARK"});
    Release({wheel, axle});
    vault->Revise(editor, {wheel}, {});
    Store("wheel.SPARK", {}, wheel);
    const Id order = Order({wheel});
    EXPECT_EQ(EffectOn(order, axle), Effect::Open) << "it was released with the old wheel";
    EXPECT_EQ(EffectOn(order, cart), Effect::Follows);
    EXPECT_EQ(EffectOn(order, car), Effect::Follows);
    const auto impact = vault->Order(order).impact;
    ASSERT_EQ(impact.size(), 3U);
    EXPECT_EQ(impact.back().path, "car.SPARKS");
    EXPECT_EQ(impact.back().distance, 2);
    EXPECT_TRUE(impact.back().isTop);

    Move(order, OrderState::InReview);
    EXPECT_REFUSED(Move(order, OrderState::Approved), "holds an old version of wheel.SPARK");
    vault->KeepOldVersion(editor, order, {axle}, "Still strong enough");
    EXPECT_EQ(EffectOn(order, axle), Effect::Keeps);
    Move(order, OrderState::Approved);
    Move(order, OrderState::Released);
    EXPECT_EQ(vault->Details(axle).uses.at(0).version, 1);
    EXPECT_EQ(vault->Details(cart).uses.at(0).version, 2);
    // Later changes do not alter what the order says.
    Store("late.SPARKS", {"wheel.SPARK"});
    EXPECT_EQ(vault->Order(order).impact.size(), 3U);
    EXPECT_EQ(vault->Order(order).files.at(0).before, 1);
    EXPECT_EQ(vault->Order(order).files.at(0).version, 2);
}

TEST_F(OrdersTest, ANewUseAfterTheApprovalStopsTheRelease) {
    const Id wheel = Store("wheel.SPARK");
    const Id cart = Store("cart.SPARKS", {"wheel.SPARK"});
    const Id order = Order({wheel});
    Move(order, OrderState::InReview);
    Move(order, OrderState::Approved);
    Store("cart.SPARKS", {"wheel.SPARK"}, cart); // The reviewers know that it follows.
    Store("bike.SPARKS", {"wheel.SPARK"});
    EXPECT_REFUSED(Move(order, OrderState::Released), "has changed since");
    EXPECT_EQ(Get(wheel).state, State::InReview);
    Move(order, OrderState::Draft);
    EXPECT_EQ(Get(wheel).state, State::InWork);
    Move(order, OrderState::InReview);
    Move(order, OrderState::Approved);
    Move(order, OrderState::Released);
    EXPECT_EQ(Get(wheel).state, State::Released);
}

TEST_F(OrdersTest, AnObsoletePartNeedsToBeOutOfUse) {
    const Id wheel = Store("wheel.SPARK");
    const Id cart = Store("cart.SPARKS", {"wheel.SPARK"});
    EXPECT_REFUSED(Order({wheel}, OrderAction::MakeObsolete), "Only a released file");
    Release({wheel});
    const Id order = Order({wheel}, OrderAction::MakeObsolete);
    EXPECT_EQ(EffectOn(order, cart), Effect::Blocks);
    EXPECT_REFUSED(vault->Revise(editor, {wheel}, {}), "in change order");
    Move(order, OrderState::InReview);
    EXPECT_REFUSED(Move(order, OrderState::Approved), "still uses wheel.SPARK");
    Move(order, OrderState::Draft);
    Store("cart.SPARKS", {}, cart);
    Move(order, OrderState::InReview);
    Move(order, OrderState::Approved);
    Move(order, OrderState::Released);
    EXPECT_EQ(Get(wheel).state, State::Obsolete);
}

TEST_F(OrdersTest, ACancelledOrderSetsItsFilesFree) {
    const Id wheel = Store("wheel.SPARK");
    const Id order = Order({wheel});
    Move(order, OrderState::Cancelled);
    EXPECT_REFUSED(Move(order, OrderState::Draft), "cannot become");
    EXPECT_REFUSED(vault->RewriteOrder(editor, order, "Other", {}), "Only a draft");
    Release({wheel});
    EXPECT_EQ(vault->Orders().size(), 1U);
    EXPECT_REFUSED(vault->MoveOrder(approver, Order({}), OrderState::InReview, {}), "Add files");
}

TEST_F(OrdersTest, TheRecordShowsWhenSomeoneChangedIt) {
    const Id wheel = Store("wheel.SPARK");
    Release({wheel}); // Also without a change order
    const Id order = Order({});
    ASSERT_TRUE(vault->Order(order).isIntact);
    Database database((Place() / "vault.db").string());
    EXPECT_REFUSED(database.Run("UPDATE audit SET user = 'Someone else' WHERE id = 1"), "never changes");
    EXPECT_REFUSED(database.Run("DELETE FROM audit"), "never changes");
    database.Script("DROP TRIGGER audit_stays");
    database.Run("UPDATE audit SET user = 'Someone else' WHERE id = 1");
    EXPECT_FALSE(vault->Order(order).isIntact);
}

} // namespace
