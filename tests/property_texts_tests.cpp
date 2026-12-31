// Properties that Spark Vault reads and writes in the files of SPARK3D.
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/property_texts.hpp"
#include "spark3d/package/writer.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace spark3d::package;
using nlohmann::json;

namespace {

class PropertyTextsTest : public testing::Test {
protected:
    void SetUp() override {
        file = std::filesystem::path(testing::TempDir()) / (std::string("properties-") + testing::UnitTest::GetInstance()->current_test_info()->name() + ".SPARK");
        std::filesystem::remove(file);
    }
    void TearDown() override { std::filesystem::remove(file); }
    std::string Bytes() const {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    std::filesystem::path file;
};

TEST_F(PropertyTextsTest, OfAPart) {
    const json part{{"version", 3}, {"features", json::array()}, {"properties", {{"material", "Steel"}}}, {"records", {{"project", R"({"vendor":"Acme","cost":"4"})"}, {"browser", "{}"}}}};
    ASSERT_EQ(SaveAt(file, Kind::Part, {{"document.json", part.dump(), 3}}), "");
    EXPECT_EQ(PropertyTextsOf(file), (PropertyTexts{{"Cost", "4"}, {"Vendor", "Acme"}})) << "also in the older form, as a text";
    ASSERT_EQ(SetPropertyTexts(file, {{"vendor", "Bolts & Co"}, {"Cost", ""}, {"Color", "Red"}}), "");
    EXPECT_EQ(PropertyTextsOf(file), (PropertyTexts{{"Color", "Red"}, {"Vendor", "Bolts & Co"}}));
    ASSERT_EQ(SetPropertyTexts(file, {{"color", "Blue"}}), "");
    EXPECT_EQ(PropertyTextsOf(file).at("Color"), "Blue");
    const std::string before = Bytes();
    ASSERT_EQ(SetPropertyTexts(file, {{"Color", "Blue"}, {"Title", ""}}), "");
    EXPECT_EQ(Bytes(), before) << "nothing to change";
    ASSERT_EQ(SetPropertyTexts(file, {{"Color", ""}, {"Vendor", ""}}), "");
    EXPECT_TRUE(PropertyTextsOf(file).empty());
    const auto whole = Reader::OpenFile(file);
    ASSERT_TRUE(whole);
    const auto kept = json::parse(whole->In({}).Read("document.json").value());
    EXPECT_EQ(kept["properties"]["material"], "Steel");
    EXPECT_EQ(kept["records"]["browser"], "{}");
}

TEST_F(PropertyTextsTest, OfADrawing) {
    const json block{{"title", "Lid"}, {"number", ""}, {"author", "Ada"}, {"revision", "B"}, {"date", ""}};
    const json sheets{{"format", "SPARK3D drawing"}, {"version", 1}, {"models", json::array()}, {"records", json::object()}, {"properties", {{"drawing", {{"titleBlock", block}}}}}};
    ASSERT_EQ(SaveAt(file, Kind::Drawing, {{"drawing.json", sheets.dump(), 1}}), "");
    EXPECT_EQ(PropertyTextsOf(file), (PropertyTexts{{"Designer", "Ada"}, {"Title", "Lid"}}));
    ASSERT_EQ(SetPropertyTexts(file, {{"Part Number", "D-1"}, {"Designer", ""}, {"Vendor", "Acme"}}), "");
    EXPECT_EQ(PropertyTextsOf(file), (PropertyTexts{{"Part Number", "D-1"}, {"Title", "Lid"}, {"Vendor", "Acme"}}));
    const auto kept = json::parse(Reader::OpenFile(file)->In({}).Read("drawing.json").value());
    EXPECT_EQ(kept["properties"]["drawing"]["titleBlock"]["author"], "") << "programs expect it to be there";
    EXPECT_EQ(kept["properties"]["drawing"]["titleBlock"]["revision"], "B");
}

TEST_F(PropertyTextsTest, OfOtherFiles) {
    std::ofstream(file) << "no package";
    EXPECT_TRUE(PropertyTextsOf(file).empty());
    EXPECT_FALSE(SetPropertyTexts(file, {{"Title", "Lid"}}).empty());
    EXPECT_EQ(Bytes(), "no package");
    std::filesystem::remove(file);
    ASSERT_EQ(SaveAt(file, Kind::Presentation, {{"presentation.json", "{}", 1}}), "");
    EXPECT_EQ(SetPropertyTexts(file, {{"Title", "Lid"}}), "This file has no properties");
}

TEST_F(PropertyTextsTest, DamagedRenderSettingsAreNoCrash) {
    const auto rename = [this](const std::string& render) {
        const json part{{"version", 3}, {"features", json::array({{{"component", "bolt.SPARK"}}})}, {"properties", {{"render", render}}}};
        EXPECT_EQ(SaveAt(file, Kind::Part, {{"document.json", part.dump(), 3}}), "");
        return ChangeFileLinks(file, [](const std::string&) { return std::string("nut.SPARK"); });
    };
    EXPECT_FALSE(rename(std::string(300000, '[')).empty()) << "refused, as when such a file is opened";
    ASSERT_EQ(rename("{"), "");
    const auto kept = json::parse(Reader::OpenFile(file)->In({}).Read("document.json").value());
    EXPECT_EQ(kept["features"][0]["component"], "nut.SPARK");
    EXPECT_EQ(kept["properties"]["render"], "{") << "left as it was";
}

} // namespace
