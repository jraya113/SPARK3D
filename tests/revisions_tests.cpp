// The revisions of the parts, assemblies and drawings in one SPARK3D file.
#include "spark3d/package/documents.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/package/writer.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::package;
using nlohmann::json;

/// A document with a size, and with the parts that it uses
json Document(double size, const std::vector<std::string>& parts = {}) {
    json features = json::array({{{"type", "Box"}, {"size", size}}});
    for (const auto& part : parts) {
        features.push_back({{"type", "Component"}, {"component", part}});
    }
    return {{"version", 3}, {"features", features}, {"properties", {{"view", "front"}}}, {"nextFeature", 2}};
}

std::string BytesOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

class RevisionsTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_revisions_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        file = folder / "Pump.SPARK";
        // The pump has a drive with a shaft in it, and a cover.
        Save("parts/Shaft", Document(10.0));
        Save("parts/Cover", Document(20.0));
        Save("parts/Drive", Document(30.0, {"#parts/Shaft"}));
        Save("", Document(40.0, {"#parts/Drive", "#parts/Cover"}));
    }
    void TearDown() override { fs::remove_all(folder); }

    [[nodiscard]] fs::path At(const std::string& inside) const { return AddressOf({file, inside}); }

    void Save(const std::string& inside, const json& document) const {
        if (!fs::exists(file)) {
            ASSERT_EQ(SaveAt(file, Kind::Assembly, {{"document.json", Document(0.0).dump(1), 3}}), "");
        }
        ASSERT_EQ(SaveAt(At(inside), Kind::Part, {{"document.json", document.dump(1), 3}}), "");
    }
    void SaveDrawing(const std::string& note) const {
        const json drawing{{"version", 1}, {"models", {{{"id", 0}, {"file", "#parts/Shaft"}}}}, {"records", json::object()}, {"properties", {{"drawing", note}}}};
        ASSERT_EQ(SaveAt(At("drawings/Shaft"), Kind::Drawing, {{"drawing.json", drawing.dump(1), 1}}), "");
    }
    [[nodiscard]] std::string Now(const std::string& inside) const { return RevisionsIn(file)[inside].now; }
    /// Pump, drive, shaft and cover
    [[nodiscard]] std::string All() const { return Now("") + Now("parts/Drive") + Now("parts/Shaft") + Now("parts/Cover"); }

    fs::path folder;
    fs::path file;
};

TEST_F(RevisionsTest, NothingHappensBeforeTheFirstRelease) {
    EXPECT_EQ(All(), "");
    Save("parts/Shaft", Document(11.0));
    EXPECT_EQ(All(), "");
}

TEST_F(RevisionsTest, AReleaseTakesEverythingThatTheAssemblyUses) {
    Save("parts/Spare", Document(5.0));
    ASSERT_EQ(Release(file), "");
    EXPECT_EQ(All(), "AAAA");
    EXPECT_EQ(Now("parts/Spare"), "");
    EXPECT_FALSE(RevisionsIn(file)[""].isChanged);
}

TEST_F(RevisionsTest, OnlyTheChangedPartAndItsAssembliesGoUp) {
    ASSERT_EQ(Release(file), "");
    Save("parts/Shaft", Document(11.0));
    EXPECT_EQ(All(), "BBBA");
    EXPECT_TRUE(RevisionsIn(file)["parts/Drive"].isChanged);
    EXPECT_FALSE(RevisionsIn(file)["parts/Cover"].isChanged);
}

TEST_F(RevisionsTest, SeveralChangesRaiseARevisionOnce) {
    ASSERT_EQ(Release(file), "");
    Save("parts/Shaft", Document(11.0));
    Save("parts/Shaft", Document(12.0));
    Save("parts/Cover", Document(21.0));
    Save("", Document(41.0, {"#parts/Drive", "#parts/Cover"}));
    EXPECT_EQ(All(), "BBBB");
    ASSERT_EQ(Release(file), "");
    Save("parts/Cover", Document(22.0));
    EXPECT_EQ(All(), "CBBC");
}

TEST_F(RevisionsTest, UndoingAChangeGivesTheOldRevisionBack) {
    ASSERT_EQ(Release(file), "");
    const auto before = BytesOf(file);
    Save("parts/Shaft", Document(11.0));
    Save("parts/Shaft", Document(10.0)); // Without the revision, as from a window that was open all the time
    EXPECT_EQ(All(), "AAAA");
    EXPECT_EQ(BytesOf(file), before);
}

TEST_F(RevisionsTest, AWindowWithAnEarlierRevisionDoesNotBringItBack) {
    ASSERT_EQ(Release(file), "");
    json shaft = Document(11.0);
    shaft["records"]["project"]["revision"] = "A";
    Save("parts/Shaft", shaft);
    ASSERT_EQ(Release(file), "");
    EXPECT_EQ(Now("parts/Shaft"), "B");
    Save("parts/Shaft", shaft);
    EXPECT_EQ(Now("parts/Shaft"), "B");
    shaft["features"][0]["size"] = 12.0;
    Save("parts/Shaft", shaft);
    EXPECT_EQ(All(), "CCCA");
    EXPECT_EQ(RevisionOfReleased(At("parts/Shaft")), "C");
    EXPECT_EQ(RevisionsIn(file)["parts/Shaft"].released, "B");
}

TEST_F(RevisionsTest, SomebodyElseCanDecideOnTheRevision) {
    ASSERT_EQ(Release(file, "D"), "");
    EXPECT_EQ(All(), "DAAA");
    Save("parts/Shaft", Document(11.0));
    EXPECT_EQ(All(), "EBBA");
}

TEST_F(RevisionsTest, LookingAtAPartIsNoChange) {
    ASSERT_EQ(Release(file), "");
    json shaft = Document(10.0);
    shaft["properties"]["view"] = "top";
    shaft["nextFeature"] = 9;
    Save("parts/Shaft", shaft);
    EXPECT_EQ(All(), "AAAA");
}

TEST_F(RevisionsTest, ADrawingBelongsToItsPart) {
    SaveDrawing("one view");
    ASSERT_EQ(Release(At("drawings/Shaft")), "");
    EXPECT_EQ(Now("parts/Shaft"), "A");
    EXPECT_EQ(Now("drawings/Shaft"), "A");
    EXPECT_EQ(Now(""), "");
    ASSERT_EQ(Release(file), "");
    SaveDrawing("two views");
    EXPECT_EQ(Now("drawings/Shaft"), "B");
    EXPECT_EQ(All(), "BBBA");
}

TEST_F(RevisionsTest, ARevisionThatSomebodyTypedStays) {
    json shaft = Document(10.0);
    shaft["records"]["project"] = {{"revision", "P9"}, {"partNumber", "4711"}};
    Save("parts/Shaft", shaft);
    ASSERT_EQ(Release(file), "");
    EXPECT_EQ(All(), "AAP9A");
    shaft["features"][0]["size"] = 11.0;
    Save("parts/Shaft", shaft);
    EXPECT_EQ(All(), "BBP10A");
    shaft["records"]["project"]["revision"] = "X1";
    Save("parts/Shaft", shaft);
    EXPECT_EQ(Now("parts/Shaft"), "X1");
}

TEST_F(RevisionsTest, TheContentOfALinkedPartCountsOnlyWhenItIsInTheFile) {
    const auto before = ContentAt(file);
    EXPECT_EQ(before.size(), 64U);
    Save("", Document(40.0, {"#parts/Drive", "#parts/Cover", "../shared/Bolt.SPARK"}));
    const auto linked = ContentAt(file);
    EXPECT_NE(linked, before);
    Save("", Document(40.0, {"#parts/Drive", "#parts/Cover", "Bolt.SPARK"})); // Moved to another folder
    EXPECT_EQ(ContentAt(file), linked);
    EXPECT_EQ(ContentAt(folder / "Other.SPARK"), "");

    // The same for a file in memory
    std::ifstream in(file, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(in), {});
    const auto whole = spark3d::package::Reader::Open(bytes);
    ASSERT_TRUE(whole);
    EXPECT_EQ(ContentIn(*whole, ""), linked);
    EXPECT_EQ(ContentIn(*whole, "parts/Shaft"), ContentAt(file / "parts" / "Shaft.SPARK"));
    EXPECT_EQ(ContentIn(*whole, "parts/Shaft").size(), 64U);
    EXPECT_EQ(ContentIn(*whole, "parts/None"), "");
}

TEST(NextRevisionTest, SkipsLettersThatLookLikeNumbers) {
    const std::vector<std::pair<std::string, std::string>> expected{{"", "A"}, {"-", "A"}, {"A", "B"}, {"H", "J"}, {"N", "P"}, {"P", "R"}, {"W", "Y"}, {"Y", "AA"}, {"AA", "AB"},
                                                                   {"AY", "BA"}, {"I", "J"}, {"Z", "AA"}, {"b", "c"}, {"1", "2"}, {"9", "10"}, {"19", "20"}, {"P9", "P10"}, {"Rev C", "Rev D"}, {"A.", "A.1"}};
    for (const auto& [revision, next] : expected) {
        EXPECT_EQ(NextRevision(revision), next) << revision;
    }
}

} // namespace
