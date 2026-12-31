// Lists that are saved for Excel
#include "spark3d/document/table_file.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef SPARK3D_HAS_EXCEL
#include <OpenXLSX.hpp>
#endif

namespace {

using spark3d::document::WriteTable;

const std::vector<std::vector<std::string>> kRows{{"Name", "Area (m²)"}, {"Kitchen, open", "12.50"}, {"Bath \"A\"", "4"}};

std::filesystem::path Place(const char* name) {
    return std::filesystem::path(::testing::TempDir()) / name;
}

TEST(TableFile, WritesCsv) {
    const auto file = Place("spark3d_table.csv");
    const auto done = WriteTable(kRows, file, "Rooms");
    ASSERT_TRUE(done) << done.error;
    std::stringstream text;
    text << std::ifstream(file, std::ios::binary).rdbuf();
    EXPECT_NE(text.str().find("\"Kitchen, open\""), std::string::npos) << text.str();
    EXPECT_NE(text.str().find("\"Bath \"\"A\"\"\""), std::string::npos) << text.str();
    EXPECT_NE(text.str().find("12.5"), std::string::npos) << text.str();
    std::filesystem::remove(file);
}

TEST(TableFile, SaysWhenItCannotWrite) {
    EXPECT_FALSE(WriteTable(kRows, Place("no such folder") / "table.csv", "Rooms"));
}

#ifdef SPARK3D_HAS_EXCEL
TEST(TableFile, WritesNumbersForExcel) {
    const auto file = Place("spark3d_table.xlsx");
    const auto done = WriteTable(kRows, file, "Rooms");
    ASSERT_TRUE(done) << done.error;
    OpenXLSX::XLDocument read;
    read.open(file.string());
    const auto sheet = read.workbook().worksheet("Rooms");
    EXPECT_EQ(sheet.cell("A2").value().get<std::string>(), "Kitchen, open");
    EXPECT_DOUBLE_EQ(sheet.cell("B2").value().get<double>(), 12.5);
    read.close();
    std::filesystem::remove(file);
}

TEST(TableFile, KeepsPartNumbersAsTexts) {
    const auto file = Place("spark3d_part_numbers.xlsx");
    ASSERT_TRUE(WriteTable({{"Number", "Quantity"}, {"0012", "4"}, {"1E5", ""}}, file, "Parts", {0}));
    OpenXLSX::XLDocument read;
    read.open(file.string());
    const auto sheet = read.workbook().worksheet("Parts");
    EXPECT_EQ(sheet.cell("A2").value().get<std::string>(), "0012");
    EXPECT_EQ(sheet.cell("A3").value().get<std::string>(), "1E5");
    EXPECT_DOUBLE_EQ(sheet.cell("B2").value().get<double>(), 4.0);
    read.close();
    std::filesystem::remove(file);
}
#endif

} // namespace
