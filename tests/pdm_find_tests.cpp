// Looking for files in the whole vault, and changing the properties of many files at once.
#include "shared_vault.hpp"
#include "spark3d/package/property_texts.hpp"
#include "spark3d/services/pdm/file_search.hpp"

#include <algorithm>

using namespace spark3d::services::pdm;
using namespace spark3d::test;
using nlohmann::json;
namespace package = spark3d::package;

namespace {

constexpr std::int64_t kNow = 1'000'000'000;

FileInfo Part(const Properties& properties, State state = State::InWork) {
    FileInfo file;
    file.properties = properties;
    file.properties[kTypeProperty] = kPartType;
    file.state = state;
    file.changedBy = "Ada";
    file.changedAt = kNow - 3 * 24 * 60 * 60;
    return file;
}

bool Finds(Compare compare, const std::string& wanted, const std::string& value) {
    FileSearch search;
    search.conditions = {{"cost", compare, wanted}};
    return Matches(search, value.empty() ? Part({}) : Part({{"Cost", value}}), kNow);
}

TEST(FileSearchTest, ComparesProperties) {
    EXPECT_TRUE(Finds(Compare::Contains, "eur", "4 EUR"));
    EXPECT_FALSE(Finds(Compare::Contains, "usd", "4 EUR"));
    EXPECT_TRUE(Finds(Compare::Is, "4 eur", "4 EUR"));
    EXPECT_FALSE(Finds(Compare::Is, "4", "4 EUR"));
    EXPECT_TRUE(Finds(Compare::IsNot, "4", "")) << "also without the property";
    EXPECT_TRUE(Finds(Compare::IsEmpty, "", ""));
    EXPECT_FALSE(Finds(Compare::IsEmpty, "", "4"));
    EXPECT_TRUE(Finds(Compare::AtLeast, "10", "$ 1,200.50")) << "as numbers, not as texts";
    EXPECT_TRUE(Finds(Compare::AtMost, "4.5", "4,50 EUR"));
    EXPECT_FALSE(Finds(Compare::AtMost, "4.4", "4,50 EUR"));
    EXPECT_FALSE(Finds(Compare::AtLeast, "1", "cheap"));
    EXPECT_FALSE(Finds(Compare::AtMost, "1", ""));
}

TEST(FileSearchTest, LooksAtStatePersonTypeAndTime) {
    const auto part = Part({}, State::Released);
    EXPECT_TRUE(Matches({}, part, kNow));
    EXPECT_TRUE(FileSearch{}.IsEmpty());
    FileSearch search;
    search.states = {State::Released, State::Obsolete};
    search.type = kPartType;
    search.person = "ada";
    search.days = 4;
    EXPECT_FALSE(search.IsEmpty());
    EXPECT_TRUE(Matches(search, part, kNow));
    const auto fails = [&](auto&& change) {
        auto other = search;
        change(other);
        return !Matches(other, part, kNow);
    };
    EXPECT_TRUE(fails([](FileSearch& s) { s.states = {State::InWork}; }));
    EXPECT_TRUE(fails([](FileSearch& s) { s.type = kDrawingType; }));
    EXPECT_TRUE(fails([](FileSearch& s) { s.type = kOtherType; }));
    EXPECT_TRUE(fails([](FileSearch& s) { s.role = FileSearch::Person::HasIt; })) << "nobody has it checked out";
    EXPECT_TRUE(fails([](FileSearch& s) { s.days = 2; }));
}

TEST(FileSearchTest, IsSaved) {
    FileSearch search{"Dear bolts", "bolt", {{"Cost", Compare::AtLeast, "10"}, {"Vendor", Compare::IsEmpty, ""}}, {State::InReview}, kPartType, "Ada", FileSearch::Person::HasIt, 7};
    FileSearch all;
    all.name = "All";
    EXPECT_EQ(SearchesFrom(ToText({search, all})), (std::vector<FileSearch>{search, all}));
    EXPECT_TRUE(SearchesFrom("no json").empty());
    EXPECT_EQ(SearchesFrom(R"([{"name":"a"},{"name":5},{"name":"b","states":[9],"conditions":[{"name":"x","compare":77}]}])").size(), 2U);
}

class PropertiesOfManyTest : public SharedVaultTest {
protected:
    static json WithVendor(double size, const std::string& vendor) {
        auto model = Model(size);
        model["records"]["project"] = {{"vendor", vendor}, {"title", "=<Vendor> part"}};
        return model;
    }
    static FileInfo At(Device& device, const std::string& path) { return device.client->FilesAt({path}).at(0); }
};

TEST_F(PropertiesOfManyTest, EachFileGetsAVersion) {
    auto office = Open("Office");
    SaveModel(office.root / "bolt.SPARK", WithVendor(1, "Acme"));
    SaveModel(office.root / "nut.SPARK", Model(2));
    SaveModel(office.root / "plate.SPARK", Model(3));
    Write(office.root / "notes.txt", "text");
    Add(office, {office.root / "bolt.SPARK", office.root / "nut.SPARK", office.root / "plate.SPARK", office.root / "notes.txt"});
    const auto bolt = At(office, "bolt.SPARK"), nut = At(office, "nut.SPARK"), plate = At(office, "plate.SPARK"), notes = At(office, "notes.txt");
    EXPECT_EQ(bolt.properties.at("Vendor"), "Acme");
    EXPECT_FALSE(bolt.properties.contains("Title")) << "only Spark Designer can calculate it";
    office.files->CheckOut({plate.id});

    auto found = office.files->PropertiesIn({bolt.id, notes.id});
    EXPECT_EQ(found.at(0).texts.at("Title"), "=<Vendor> part");
    EXPECT_EQ(found.at(0).problem, "");
    EXPECT_EQ(found.at(1).problem, "has no properties");

    const auto result = office.files->ChangeProperties({{bolt.id, {{"Vendor", "Bolts & Co"}}}, {nut.id, {{"Vendor", "Bolts & Co"}, {"Color", "Red"}}}, {plate.id, {{"Cost", "7"}}}}, "New vendor");
    EXPECT_EQ(result.changed.size(), 3U);
    const auto now = At(office, "nut.SPARK");
    EXPECT_EQ(now.version, 2);
    EXPECT_EQ(now.comment, "New vendor");
    EXPECT_EQ(now.checkedOutBy, "");
    EXPECT_EQ(now.properties.at("Vendor"), "Bolts & Co");
    EXPECT_EQ(now.properties.at("Color"), "Red");
    EXPECT_EQ(office.files->StateOf(now), LocalState::Current);
    EXPECT_EQ(At(office, "plate.SPARK").version, 1) << "the user checks it in with the other changes";
    EXPECT_EQ(office.files->StateOf(At(office, "plate.SPARK")), LocalState::Changed);
    EXPECT_EQ(package::PropertyTextsOf(office.root / "plate.SPARK").at("Cost"), "7");

    office.files->ChangeProperties({{nut.id, {{"Color", "Red"}}}}, "Again");
    EXPECT_EQ(At(office, "nut.SPARK").version, 2) << "nothing changed";
}

TEST_F(PropertiesOfManyTest, OneThatCannotChangeStopsAll) {
    auto office = Open("Office");
    auto laptop = Open("Laptop");
    SaveModel(office.root / "bolt.SPARK", Model(1));
    SaveModel(office.root / "nut.SPARK", Model(2));
    Add(office, {office.root / "bolt.SPARK", office.root / "nut.SPARK"});
    const Id bolt = At(office, "bolt.SPARK").id, nut = At(office, "nut.SPARK").id;
    const auto change = [&](Device& device) { return ErrorOf([&]() { device.files->ChangeProperties({{bolt, {{"Cost", "7"}}}, {nut, {{"Cost", "7"}}}}, {}); }); };
    office.files->Protect({office.root / "nut.SPARK"});
    EXPECT_NE(change(office).find("not saved"), std::string::npos);
    office.files->Protect({});
    office.client->SetState({nut}, State::Released, {});
    EXPECT_EQ(change(office), "nut.SPARK is Released.");
    EXPECT_EQ(At(office, "bolt.SPARK").version, 1);
    EXPECT_EQ(At(office, "bolt.SPARK").checkedOutBy, "");
    office.client->Revise({nut}, {});
    office.files->CheckOut({nut});
    laptop = Open("Laptop"); // Later, when it no longer trusts what it has read
    EXPECT_EQ(change(laptop), "nut.SPARK is checked out on the computer Office.");
}

} // namespace
