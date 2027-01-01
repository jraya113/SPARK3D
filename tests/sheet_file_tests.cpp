#include "spark3d/document/component.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/package.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace spark3d::document;

class SheetFileTest : public ::testing::Test {
protected:
    SheetFileTest()
        : folder(std::filesystem::temp_directory_path() /
                 ("spark3d_sheets_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()))) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder / "sheets");
    }
    ~SheetFileTest() override {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }

    void Write(const std::string& text) const {
        const spark3d::package::Entry entry{std::string(spark3d::package::kDrawingEntry), text};
        std::ofstream(File(), std::ios::binary) << spark3d::package::Write({&entry, 1}).value();
    }
    [[nodiscard]] std::filesystem::path File() const { return folder / "sheets" / "press.spark3ddraw"; }

    std::filesystem::path folder;
};

TEST_F(SheetFileTest, KeepsEverythingAndMovesWithItsModels) {
    const SheetFile sheets{{{0, ComponentFileName(folder / "frame.spark3d")}, {3, ComponentFileName(folder / "sheets" / "ram.spark3d")}},
                           {{"lengthUnit", "in"}},
                           {{"drawing", "text"}}};
    ASSERT_TRUE(SaveSheetFile(sheets, File()));
    const auto read = LoadSheetFile(File());
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.models, sheets.models);
    EXPECT_EQ(read.value.records, sheets.records);
    EXPECT_EQ(read.value.properties, sheets.properties);

    // The file does not say where on the computer it is.
    std::ifstream in(File(), std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    in.close();
    const auto text = spark3d::package::Reader::Open(bytes)->Read(spark3d::package::kDrawingEntry).value();
    EXPECT_NE(text.find("\"../frame.spark3d\""), std::string::npos) << text;
    EXPECT_EQ(text.find(folder.filename().string()), std::string::npos) << text;

    const auto moved = folder.parent_path() / (folder.filename().string() + "_moved");
    std::filesystem::remove_all(moved);
    std::filesystem::rename(folder, moved);
    const auto there = LoadSheetFile(moved / "sheets" / "press.spark3ddraw");
    ASSERT_TRUE(there) << there.error;
    EXPECT_EQ(there.value.models.at(0), ComponentFileName(moved / "frame.spark3d"));
    std::filesystem::rename(moved, folder);
}

TEST_F(SheetFileTest, LooksOnlyBesideItselfForModelsOnAnotherComputer) {
    Write(R"({"format":"SPARK3D drawing","version":1,"records":{},"properties":{},"models":[{"id":1,"file":"//server/parts/ram.spark3d"}]})");
    const auto read = LoadSheetFile(File());
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.models.at(1), ComponentFileName(folder / "sheets" / "ram.spark3d"));
}

TEST_F(SheetFileTest, RefusesWhatItCannotRead) {
    const auto error = [this]() { return LoadSheetFile(File()).error; };
    EXPECT_FALSE(LoadSheetFile(File())) << "there is no file";
    Write("{}");
    EXPECT_NE(error().find("not a Spark Designer drawing"), std::string::npos) << error();
    Write(R"({"format":"SPARK3D drawing","version":99})");
    EXPECT_NE(error().find("newer version"), std::string::npos) << error();
    Write(R"({"format":"SPARK3D drawing","version":1})");
    EXPECT_NE(error().find("damaged"), std::string::npos) << error();
    Write(R"({"format":"SPARK3D drawing","version":1,"records":{},"properties":{},"models":[{"id":1,"file":"a.spark3d"},{"id":1,"file":"b.spark3d"}]})");
    EXPECT_NE(error().find("same number"), std::string::npos) << error();
}

} // namespace
