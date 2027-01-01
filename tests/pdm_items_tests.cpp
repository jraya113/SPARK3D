// Records of part numbers, the list for the workshop, and what changed between two lists.
#include "shared_vault.hpp"
#include "spark3d/services/pdm/items.hpp"
#include "spark3d/services/pdm/vault.hpp"

#include <QCryptographicHash>

#include <algorithm>
#include <map>
#include <string>

using namespace spark3d::test;
namespace pdm = spark3d::services::pdm;

namespace {

constexpr auto kScrew = "library:iso-4017?size=M8&length=30";
using Change = pdm::ListChange;
using LinkKind = pdm::ManufacturingLink::Kind;

class ItemsTest : public testing::Test {
protected:
    void SetUp() override {
        Vault::Create(Place(), "Test vault", "Admin", "long password");
        vault = std::make_unique<Vault>(Place());
    }
    fs::path Place() const { return spark3d::test::ToPath(folder.path()) / "vault"; }
    /// Counts of others by path, and standard parts by key
    Id Store(const std::string& path, const std::string& partNumber, const std::map<std::string, int>& parts = {}, const std::map<std::string, int>& standard = {}, Id file = 0) {
        const std::string text = path + std::to_string(++number);
        CommitItem item;
        item.file = file;
        item.path = path;
        item.content = QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
        if (!partNumber.empty()) {
            item.properties[pdm::kNumberProperty] = partNumber;
        }
        item.properties["Title"] = "Title of " + path;
        item.isCounted = true;
        item.counts = parts;
        item.standardParts = standard;
        for (const auto& [part, count] : parts) {
            item.uses.push_back(part);
        }
        const auto upload = vault->IncomingFolder() / std::to_string(number);
        Write(upload, text);
        vault->AcceptContent(upload, item.content);
        if (file != 0) {
            item.baseVersion = vault->Files({file}).at(0).version;
            vault->CheckOut(editor, {file}, "PC");
        }
        return vault->CommitFiles(editor, {{item}, "Stored", false, "PC"}).front();
    }
    pdm::ManufacturingList ListOf(Id file) const {
        const auto design = vault->PartsList(file);
        return pdm::Manufacture(design, vault->Items(pdm::NumbersIn(design)));
    }
    static std::map<std::string, double> TotalsIn(const pdm::ManufacturingList& list) {
        std::map<std::string, double> totals;
        for (const auto& item : pdm::TotalsOf(list)) {
            totals[item.item.number.empty() ? item.name : item.item.number] = item.total;
        }
        return totals;
    }

    QTemporaryDir folder;
    std::unique_ptr<Vault> vault;
    int number = 0;
    const Vault::User editor{"Ed", Role::Editor};
    const Vault::User viewer{"Vic", Role::Viewer};
};

using Totals = std::map<std::string, double>;

TEST_F(ItemsTest, RecordsGoByNumber) {
    const pdm::Item glue{"G-1", "Glue", pdm::Source::Bought, "ml", "Sticky Ltd", "77", "0.05", "EUR", "Keep cool"};
    vault->StoreItems(editor, {glue, {.number = "P-1", .description = "Bracket"}});
    EXPECT_EQ(vault->Items({"g-1"}).items, std::vector{glue});
    EXPECT_EQ(vault->Items({}).items.size(), 2U);
    const Id before = vault->LastChange();
    vault->StoreItems(editor, {glue});
    EXPECT_EQ(vault->LastChange(), before) << "nothing changed";
    vault->StoreItems(editor, {{.number = "g-1", .description = "Other glue"}});
    ASSERT_EQ(vault->Items({}).items.size(), 2U);
    EXPECT_EQ(vault->Items({"G-1"}).items[0].description, "Other glue");
    vault->RemoveItems(editor, {"G-1", "unknown"});
    EXPECT_EQ(vault->Items({}).items.size(), 1U);

    const auto refused = [this](const pdm::Item& item) { return ErrorOf([&] { vault->StoreItems(editor, {item}); }); };
    EXPECT_NE(refused({.number = ""}), "");
    EXPECT_NE(refused({.number = " P"}), "");
    EXPECT_NE(refused({.number = "P", .cost = "cheap"}), "");
    EXPECT_NE(refused({.number = "P", .cost = "-1"}), "");
    EXPECT_NE(refused({.number = "P", .notes = std::string(pdm::kLongestItemText + 1, 'x')}), "");
    EXPECT_NE(ErrorOf([&] { vault->StoreItems(viewer, {glue}); }), "");
    EXPECT_NE(ErrorOf([&] { vault->RemoveItems(viewer, {"P-1"}); }), "");
    EXPECT_NE(ErrorOf([&] { vault->ChangeList(viewer, "P-1", {}); }), "");
}

TEST_F(ItemsTest, TheVaultGivesNoNumberOfAnItem) {
    auto settings = vault->Settings();
    settings.numbers = {"P-##", 1};
    vault->ChangeSettings({"Admin", Role::Administrator}, settings);
    vault->StoreItems(editor, {{.number = "P-01"}});
    EXPECT_EQ(vault->TakeNumbers(editor, 1), std::vector<std::string>{"P-02"});
}

TEST_F(ItemsTest, TheWorkshopListFollowsTheDesign) {
    Store("bolt.SPARK", "B-1");
    Store("motor/shaft.SPARK", "S-1");
    Store("motor/motor.SPARKS", "M-1", {{"motor/shaft.SPARK", 1}, {"bolt.SPARK", 4}});
    const Id top = Store("pump.SPARKS", "A-1", {{"motor/motor.SPARKS", 2}, {"bolt.SPARK", 3}}, {{kScrew, 5}});
    EXPECT_EQ(TotalsIn(ListOf(top)), (Totals{{"B-1", 11}, {"M-1", 2}, {"S-1", 2}, {kScrew, 5}}));

    // The motors come from a supplier, with their parts.
    vault->StoreItems(editor, {{.number = "m-1", .source = pdm::Source::Bought, .cost = "40", .currency = "EUR"},
                               {.number = "B-1", .source = pdm::Source::Bought, .cost = "0.5", .currency = "EUR"},
                               {.number = "A-1", .cost = "10", .currency = "USD"}});
    vault->ChangeList(editor, "A-1", {{"", "G-1", Change::Kind::Add, 2.5}, {"", kScrew, Change::Kind::Quantity, 6}});
    auto list = ListOf(top);
    EXPECT_EQ(TotalsIn(list), (Totals{{"B-1", 3}, {"M-1", 2}, {"G-1", 2.5}, {kScrew, 6}}));
    EXPECT_EQ(list.costs, (Totals{{"EUR", 81.5}, {"USD", 10}}));
    EXPECT_EQ(list.withoutCost, 1) << "the screws. Nobody said that the glue is bought";
    EXPECT_EQ(list.items[0].item.description, "Title of pump.SPARKS");

    vault->ChangeList(editor, "a-1", {{"", "b-1", Change::Kind::LeaveOut, 0}});
    list = ListOf(top);
    EXPECT_EQ(TotalsIn(list), (Totals{{"M-1", 2}, {kScrew, 5}}));
    EXPECT_TRUE(std::ranges::any_of(list.links, [](const auto& link) { return link.kind == LinkKind::LeftOut; })) << "so that it can come back";
    // A new version of the design keeps the change.
    Store("pump.SPARKS", "A-1", {{"bolt.SPARK", 30}}, {{kScrew, 7}}, top);
    EXPECT_EQ(TotalsIn(ListOf(top)), (Totals{{kScrew, 7}}));
    vault->ChangeList(editor, "A-1", {});
    EXPECT_EQ(TotalsIn(ListOf(top)), (Totals{{"B-1", 30}, {kScrew, 7}}));
}

TEST_F(ItemsTest, OddChangesAreRefused) {
    const auto refused = [this](const Change& change) { return ErrorOf([&] { vault->ChangeList(editor, "A-1", {change}); }); };
    EXPECT_NE(refused({"", "a-1", Change::Kind::Add, 1}), "") << "itself";
    EXPECT_NE(refused({"", "B", Change::Kind::Add, 0}), "");
    EXPECT_NE(refused({"", "B", Change::Kind::Add, 1e300}), "");
    EXPECT_NE(refused({"", "B", static_cast<Change::Kind>(9), 1}), "");
    EXPECT_NE(refused({"", "", Change::Kind::Add, 1}), "");
    EXPECT_EQ(refused({"", "B", Change::Kind::Add, 0.125}), "");
    EXPECT_EQ(vault->Items({"A-1"}).changes, (std::vector<Change>{{"A-1", "B", Change::Kind::Add, 0.125}}));
    vault->StoreItems(editor, {{.number = "B"}});
    EXPECT_NE(ErrorOf([&] { vault->RemoveItems(editor, {"b"}); }).find("A-1"), std::string::npos) << "says where it is used";
}

TEST_F(ItemsTest, FilesWithoutANumberStayApart) {
    Store("a/plate.SPARK", "");
    Store("b/plate.SPARK", "");
    Store("c.SPARK", "C");
    Store("d.SPARK", "c");
    const Id top = Store("top.SPARKS", "", {{"a/plate.SPARK", 1}, {"b/plate.SPARK", 2}, {"c.SPARK", 3}, {"d.SPARK", 4}});
    const auto totals = pdm::TotalsOf(ListOf(top));
    ASSERT_EQ(totals.size(), 3U);
    EXPECT_EQ(totals[0].total, 7) << "one number, two files";
}

TEST_F(ItemsTest, ComparesTwoVersions) {
    const Id bolt = Store("bolt.SPARK", "B-1");
    Store("plate.SPARK", "P-1");
    Store("cover.SPARK", "C-1");
    const Id top = Store("pump.SPARKS", "A-1", {{"bolt.SPARK", 3}, {"plate.SPARK", 1}}, {{kScrew, 2}});
    vault->SetState({"Ann", Role::Approver}, {bolt, vault->FilesAt({"plate.SPARK"}).at(0).id, top}, State::Released, {});
    vault->Revise({"Ann", Role::Approver}, {top}, {});
    Store("pump.SPARKS", "A-1", {{"bolt.SPARK", 4}, {"cover.SPARK", 1}}, {{kScrew, 2}}, top);
    const int latest = vault->Files({top}).at(0).version;
    const auto differences = pdm::CompareLists(vault->PartsList(top, 1), vault->PartsList(top, latest));
    ASSERT_EQ(differences.size(), 3U);
    EXPECT_EQ(differences[0].before->total, 3);
    EXPECT_EQ(differences[0].after->total, 4);
    EXPECT_FALSE(differences[1].before) << "the cover is new";
    EXPECT_FALSE(differences[2].after) << "the plate is gone";
    EXPECT_TRUE(pdm::CompareLists(vault->PartsList(top, 1), vault->PartsList(top, 1)).empty());
}

class SharedItemsTest : public SharedVaultTest {};

TEST_F(SharedItemsTest, AllDevicesOfADriveVaultSeeThem) {
    auto office = Open("Office");
    office.client->StoreItems({{.number = "G-1", .description = "Glue", .source = pdm::Source::Bought, .cost = "0.05"}});
    office.client->ChangeList("A-1", {{"", "G-1", Change::Kind::Add, 0.1}});
    auto home = Open("Home");
    const auto book = home.client->Items({"A-1"});
    ASSERT_EQ(book.items.size(), 1U) << "also the record of what was added";
    EXPECT_EQ(book.items[0].cost, "0.05");
    EXPECT_EQ(book.changes, (std::vector<Change>{{"A-1", "G-1", Change::Kind::Add, 0.1}}));
    int newest = 0;
    for (const auto& item : Drive()->Find("spark3d", "entry", vault.id)) {
        newest = std::max(newest, json::parse(Drive()->Read({item.id}).front().value()).at("format").get<int>());
    }
    EXPECT_EQ(newest, 8);
    home.client->ChangeList("A-1", {});
    home.client->RemoveItems({"G-1"});
    EXPECT_TRUE(Open("Shop").client->Items({}).items.empty());
}

TEST(ItemCostTest, IsANumberWithAPoint) {
    EXPECT_EQ(pdm::CostOf("3.50"), 3.5);
    EXPECT_EQ(pdm::CostOf("0"), 0.0);
    for (const char* text : {"", "3,50", "1,000", "abc", "nan", "inf", "-2", "3 EUR"}) {
        EXPECT_FALSE(pdm::CostOf(text)) << text;
    }
}

} // namespace
