// Comments on versions, the rules for reviews, and the list of what waits for a user.
#include "shared_vault.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QCryptographicHash>

#include <algorithm>
#include <map>

using namespace spark3d::test;

namespace {

#define EXPECT_REFUSED(expression, part)                                            \
    do {                                                                            \
        const std::string reason = ErrorOf([&] { static_cast<void>(expression); }); \
        EXPECT_FALSE(reason.empty());                                               \
        EXPECT_NE(reason.find(part), std::string::npos) << reason;                  \
    } while (false)

class ReviewsTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Place(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
    }
    fs::path Place() const { return spark3d::test::ToPath(folder.path()) / "vault"; }
    Id Store(const Vault::User& by, const std::string& path, Id file = 0) {
        const std::string text = path + std::to_string(++number);
        CommitItem item;
        item.file = file;
        item.path = path;
        item.content = QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / std::to_string(number);
        Write(upload, text);
        vault->AcceptContent(upload, item.content);
        if (file != 0) {
            item.baseVersion = vault->Files({file}).at(0).version;
            vault->CheckOut(by, {file}, "PC");
        }
        return vault->CommitFiles(by, {{item}, "Stored", false, "PC"}).front();
    }
    void SetRules(bool secondPerson, bool notesDone) {
        auto settings = vault->Settings();
        settings.reviews = {secondPerson, notesDone};
        vault->ChangeSettings(admin, settings);
    }
    std::vector<Task::Kind> Waits(const Vault::User& user) const {
        std::vector<Task::Kind> kinds;
        for (const auto& task : vault->TasksOf(user)) {
            kinds.push_back(task.kind);
        }
        return kinds;
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    int number = 0;
    const Vault::User admin{"Admin", Role::Administrator};
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User approver{"Ann", Role::Approver};
    const Vault::User other{"Bob", Role::Approver};
    const Vault::User viewer{"Vic", Role::Viewer};
};

using Kinds = std::vector<Task::Kind>;

TEST_F(ReviewsTest, NotesStayWithTheirVersion) {
    const Id part = Store(editor, "part.SPARK");
    const Id first = vault->AddNote(viewer, part, 1, "The hole is too small.\nMake it 8 mm.", R"([[0.1,0.2]])");
    Store(editor, "part.SPARK", part);
    vault->AddNote(approver, part, 2, "", "[]");
    auto notes = vault->Notes({part});
    ASSERT_EQ(notes.size(), 2U);
    EXPECT_EQ(notes[0].version, 1);
    EXPECT_EQ(notes[0].path, "part.SPARK");
    EXPECT_EQ(notes[0].author, "Vic");
    EXPECT_EQ(notes[0].marks, "[[0.1,0.2]]");
    EXPECT_EQ(notes[1].version, 2);
    EXPECT_EQ(vault->Details(part).history.front().action, "Wrote a comment");
    EXPECT_EQ(vault->Details(part).history.back().action, "Added");

    EXPECT_REFUSED(vault->FinishNote(viewer, notes[1].id, true), "role"); // It is not theirs.
    const Id before = vault->LastChange();
    vault->FinishNote(viewer, first, false);
    EXPECT_EQ(vault->LastChange(), before) << "it is open already";
    vault->FinishNote(editor, first, true);
    EXPECT_EQ(vault->Notes({part})[0].doneBy, "Ed");
    vault->FinishNote(viewer, first, false);
    EXPECT_EQ(vault->Notes({part})[0].doneBy, "");
    EXPECT_REFUSED(vault->AddNote(viewer, part, 3, "x", ""), "version");
    EXPECT_REFUSED(vault->AddNote(viewer, part, 1, "", ""), "Write a comment");
    EXPECT_REFUSED(vault->AddNote(viewer, part, 1, std::string(kLongestNote + 1, 'x'), ""), "too long");
    EXPECT_REFUSED(vault->AddNote(viewer, part, 1, "x", "no json"), "drawn");
    EXPECT_REFUSED(vault->FinishNote(editor, 99, true), "does not exist");
}

TEST_F(ReviewsTest, ASecondPersonApprovesFiles) {
    const Id own = Store(approver, "own.SPARK");
    vault->SetState(approver, {own}, State::Released, {});
    EXPECT_EQ(vault->Files({own})[0].state, State::Released) << "without the rule";
    SetRules(true, false);
    const Id part = Store(approver, "part.SPARK");
    EXPECT_REFUSED(vault->SetState(approver, {part}, State::Released, {}), "someone else has to approve");
    vault->SetState(approver, {part}, State::InReview, "Please look");
    EXPECT_EQ(Waits(approver), Kinds{});
    ASSERT_EQ(Waits(other), (Kinds{Task::Kind::ApproveFile}));
    EXPECT_EQ(vault->TasksOf(other)[0].by, "Ann");
    EXPECT_EQ(vault->TasksOf(other)[0].name, "part.SPARK");
    EXPECT_EQ(Waits(editor), Kinds{}) << "may not approve";
    EXPECT_REFUSED(vault->SetState(approver, {part}, State::Released, {}), "someone else has to approve");
    vault->SetState(other, {part}, State::Released, {});
    vault->SetState(approver, {own}, State::Obsolete, {});
    vault->SetState(approver, {own}, State::Released, {}); // Nothing new to approve
}

TEST_F(ReviewsTest, ASecondPersonApprovesOrders) {
    SetRules(true, false);
    const Id part = Store(editor, "part.SPARK");
    const Id order = vault->AddOrder(approver, "Stronger", "It broke");
    vault->AddToOrder(editor, order, {part}, OrderAction::Release);
    EXPECT_EQ(Waits(approver), Kinds{}) << "a new draft waits for nobody";
    vault->MoveOrder(other, order, OrderState::InReview, "Look at the ribs");
    EXPECT_REFUSED(vault->MoveOrder(approver, order, OrderState::Approved, {}), "You started change order 1");
    EXPECT_REFUSED(vault->MoveOrder(other, order, OrderState::Approved, {}), "You sent change order 1 to review");
    EXPECT_EQ(Waits(approver), Kinds{});
    const auto waiting = vault->TasksOf(admin);
    ASSERT_EQ(waiting.size(), 1U) << "the file itself is no task of its own";
    EXPECT_EQ(waiting[0].kind, Task::Kind::ApproveOrder);
    EXPECT_EQ(waiting[0].order, order);
    EXPECT_EQ(waiting[0].name, "Stronger");
    EXPECT_EQ(waiting[0].by, "Bob");
    EXPECT_EQ(waiting[0].text, "Look at the ribs");
    vault->MoveOrder(admin, order, OrderState::Draft, "Too thin");
    ASSERT_EQ(Waits(approver), (Kinds{Task::Kind::ReworkOrder}));
    EXPECT_EQ(vault->TasksOf(approver)[0].text, "Too thin");
    EXPECT_EQ(Waits(other), Kinds{});
    vault->MoveOrder(editor, order, OrderState::InReview, {});
    vault->MoveOrder(admin, order, OrderState::Approved, {});
    EXPECT_EQ(Waits(approver), (Kinds{Task::Kind::ReleaseOrder}));
    vault->MoveOrder(approver, order, OrderState::Released, {}); // Approved by someone else
    EXPECT_EQ(vault->Files({part})[0].state, State::Released);
    EXPECT_EQ(Waits(admin), Kinds{});
}

TEST_F(ReviewsTest, OpenNotesHoldTheRelease) {
    const Id part = Store(editor, "part.SPARK");
    const Id note = vault->AddNote(viewer, part, 1, "Wrong material", {});
    vault->AddNote(editor, part, 1, "For me", {});
    ASSERT_EQ(Waits(editor), (Kinds{Task::Kind::AnswerNote})) << "their own comment is no task";
    EXPECT_EQ(vault->TasksOf(editor)[0].text, "Wrong material");
    SetRules(false, true);
    EXPECT_REFUSED(vault->SetState(approver, {part}, State::Released, {}), "open comments");
    const Id order = vault->AddOrder(editor, "Release", {});
    vault->AddToOrder(editor, order, {part}, OrderAction::Release);
    vault->MoveOrder(editor, order, OrderState::InReview, {});
    EXPECT_REFUSED(vault->MoveOrder(approver, order, OrderState::Approved, {}), "open comments");
    for (const auto& open : vault->Notes({part})) {
        vault->FinishNote(editor, open.id, true);
    }
    EXPECT_EQ(Waits(editor), Kinds{});
    vault->MoveOrder(approver, order, OrderState::Approved, {});
    vault->FinishNote(editor, note, false);
    EXPECT_REFUSED(vault->MoveOrder(approver, order, OrderState::Released, {}), "open comments");
}

class SharedReviewsTest : public SharedVaultTest {};

TEST_F(SharedReviewsTest, OnlyWhatIsNewNeedsTheNewFormat) {
    auto office = Open("Office");
    SaveModel(office.root / "part.SPARK", Model(1));
    Add(office, {office.root / "part.SPARK"});
    const Id part = office.client->FilesAt({"part.SPARK"}).at(0).id;
    office.client->ChangeSettings(office.client->Settings());
    auto settings = office.client->Settings();
    settings.numbers.pattern = "P-###";
    office.client->ChangeSettings(settings);
    const auto formats = [&]() {
        std::map<int, int> counts;
        for (const auto& item : Drive()->Find("spark3d", "entry", vault.id)) {
            const auto entry = Drive()->Read({item.id}).front();
            ++counts[json::parse(entry.value()).at("format").get<int>()];
        }
        return counts;
    };
    EXPECT_FALSE(formats().contains(7)) << "older versions can open the vault";
    office.client->AddNote(part, 1, "Look", {});
    EXPECT_EQ(formats()[7], 1);

    auto home = Open("Home");
    ASSERT_EQ(home.client->Notes({part}).size(), 1U);
    home.client->FinishNote(home.client->Notes({part})[0].id, true);
    EXPECT_NE(home.client->Notes({part})[0].doneAt, 0);
    settings.reviews.secondPerson = true;
    office.client->ChangeSettings(settings);
    EXPECT_TRUE(Open("Shop").client->Settings().reviews.secondPerson);
    settings.reviews.secondPerson = false;
    office.client->ChangeSettings(settings);
    EXPECT_EQ(formats()[7], 4) << "an older version would not know that the rule ended";
    EXPECT_TRUE(home.client->Tasks().empty());
}

} // namespace
