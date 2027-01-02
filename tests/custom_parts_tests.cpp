// Parts that the user adds to the Content Center.
#include "spark3d/document/component.hpp"
#include "spark3d/document/custom_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

using namespace spark3d::document;
namespace fs = std::filesystem;

class CustomPartsTest : public ::testing::Test {
protected:
    void SetUp() override {
        const std::string name = ::testing::UnitTest::GetInstance()->current_test_info()->name();
        place = fs::temp_directory_path() / ("spark3d_custom_parts_" + name);
        fs::remove_all(place);
    }
    void TearDown() override { fs::remove_all(place); }

    static DocumentState Block(double height) {
        DocumentSession session;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", height}};
        EXPECT_TRUE(session.AddFeature(f).ok);
        return session.ExportState();
    }
    static CustomPart Clip() {
        CustomPart part;
        part.name = "Clip 3/8";
        part.process = "Sheet metal";
        part.number = "A-100";
        part.supplier = "Shop";
        part.notes = "Bend twice";
        return part;
    }
    CustomPartFolder Folder() const { return CustomPartFolder(place / "parts"); }
    void WriteList(const std::string& text) const {
        fs::create_directories(place / "parts");
        std::ofstream(place / "parts" / "content-center.json", std::ios::binary) << text;
    }

    fs::path place;
};

TEST_F(CustomPartsTest, APartComesBackWithItsMaterialAndProperties) {
    ASSERT_TRUE(Folder().List());
    EXPECT_TRUE(Folder().List().value.empty()) << "There is no folder yet";
    const auto* steel = spark3d::materials::Find("Steel, Mild");
    const auto added = Folder().Add(Block(5.0), Clip(), *steel, false);
    ASSERT_TRUE(added) << added.error;
    EXPECT_EQ(added.value.file, "Clip 3-8.SPARK") << "A slash is no part of a file name";
    EXPECT_EQ(added.value.material, steel->name);
    const auto all = Folder().List();
    ASSERT_TRUE(all) << all.error;
    ASSERT_EQ(all.value.size(), 1U);
    EXPECT_EQ(all.value.front(), added.value);

    ComponentLibrary library;
    const auto part = library.Load(ComponentFileName(Folder().PathOf(added.value)));
    ASSERT_TRUE(IsUsable(*part)) << part->error;
    EXPECT_NEAR(part->ownVolume, 500.0, 1.0e-6);
    EXPECT_EQ(part->properties.at("material"), steel->name);
    EXPECT_EQ(TextOf(PropertiesOf(*part), "Part Number"), "A-100");
    EXPECT_EQ(TextOf(PropertiesOf(*part), "Vendor"), "Shop");
}

TEST_F(CustomPartsTest, ASecondPartOfTheSameNameHasToReplaceTheFirst) {
    const auto first = Folder().Add(Block(5.0), Clip(), {}, false);
    ASSERT_TRUE(first) << first.error;
    auto again = Clip();
    again.name = "CLIP 3/8";
    EXPECT_FALSE(Folder().Add(Block(7.0), again, {}, false));
    const auto second = Folder().Add(Block(7.0), again, {}, true);
    ASSERT_TRUE(second) << second.error;
    EXPECT_EQ(second.value.file, first.value.file) << "Assemblies find it at the same place";
    EXPECT_EQ(Folder().List().value.size(), 1U);
    ComponentLibrary library;
    EXPECT_NEAR(library.Load(ComponentFileName(Folder().PathOf(second.value)))->ownVolume, 700.0, 1.0e-6);
}

TEST_F(CustomPartsTest, TextsAndMaterialCanBeChangedLater) {
    auto part = Folder().Add(Block(5.0), Clip(), {}, false).value;
    part.name = "Clamp";
    part.number = "B-7";
    const auto* brass = spark3d::materials::Find("brass-c36000-free-cutting");
    const auto changed = Folder().Change(part, *brass);
    ASSERT_TRUE(changed) << changed.error;
    EXPECT_EQ(changed.value.file, part.file);
    EXPECT_EQ(changed.value.material, brass->name);
    EXPECT_EQ(Folder().List().value.front(), changed.value);
    const auto state = LoadDocument(Folder().PathOf(part));
    ASSERT_TRUE(state) << state.error;
    EXPECT_EQ(ParseProjectProperties(state.value.records.at(std::string(kProjectRecord))).partNumber, "B-7");
}

TEST_F(CustomPartsTest, ARemovedPartKeepsItsFileForAssemblies) {
    const auto part = Folder().Add(Block(5.0), Clip(), {}, false).value;
    ASSERT_TRUE(Folder().Remove(part.file));
    EXPECT_TRUE(Folder().List().value.empty());
    EXPECT_TRUE(fs::exists(Folder().PathOf(part)));
    const auto next = Folder().Add(Block(6.0), Clip(), {}, false);
    ASSERT_TRUE(next) << next.error;
    EXPECT_NE(next.value.file, part.file);
}

TEST_F(CustomPartsTest, ADamagedListIsNotWrittenOver) {
    WriteList("{\"version\": 1, \"parts\": [");
    EXPECT_FALSE(Folder().List());
    EXPECT_FALSE(Folder().Add(Block(5.0), Clip(), {}, false));
    std::ifstream in(place / "parts" / "content-center.json", std::ios::binary);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), "{\"version\": 1, \"parts\": [");
    WriteList(R"({"version": 99, "parts": []})");
    EXPECT_NE(Folder().List().error.find("newer"), std::string::npos);
}

TEST_F(CustomPartsTest, AListFromElsewhereCannotLeadOutOfTheFolder) {
    WriteList(R"({"version": 1, "parts": [
        {"file": "../secret.SPARK", "name": "a", "process": "x"},
        {"file": "C:secret.SPARK", "name": "b", "process": "x"},
        {"file": "\\\\server\\share\\c.SPARK", "name": "c", "process": "x"},
        {"file": "notes.txt", "name": "d", "process": "x"},
        {"file": 5, "name": "e", "process": "x"}, 7,
        {"file": "good.SPARK", "name": "f", "process": "x"}]})");
    const auto all = Folder().List();
    ASSERT_TRUE(all) << all.error;
    ASSERT_EQ(all.value.size(), 1U);
    EXPECT_EQ(all.value.front().file, "good.SPARK");
}

TEST_F(CustomPartsTest, NamesOfDevicesAndEmptyTextsAreHandled) {
    auto part = Clip();
    part.name = "con";
    EXPECT_EQ(Folder().Add(Block(5.0), part, {}, false).value.file, "Part con.SPARK");
    part.name = " ";
    EXPECT_FALSE(ProblemWith(part).empty());
    part = Clip();
    part.process.clear();
    EXPECT_FALSE(Folder().Add(Block(5.0), part, {}, false));
}

TEST_F(CustomPartsTest, AListOfAMuchNewerVersionIsNotRead) {
    for (const char* version : {"2000000000", "4294967297"}) { // The second is 1 when only its lower half is read.
        WriteList(std::string(R"({"version": )") + version + R"(, "parts": []})");
        const auto parts = Folder().List();
        ASSERT_FALSE(parts) << version;
        EXPECT_NE(parts.error.find("newer version"), std::string::npos) << parts.error;
    }
}

} // namespace
