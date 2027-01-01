// Parameters from a CSV or Excel file.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/package/package.hpp"

#ifdef SPARK3D_HAS_EXCEL
#include <OpenXLSX.hpp>
#endif

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::document;

/// The parameters as "name=formula", or the reason why there are none.
std::vector<std::string> Read(std::string_view csv) {
    const auto cells = ReadCsv(csv);
    if (!cells) {
        return {cells.error};
    }
    const auto found = ParametersFromSheet(cells.value);
    if (!found) {
        return {found.error};
    }
    std::vector<std::string> out;
    for (const auto& p : found.value) {
        out.push_back(p.name + "=" + p.expression);
    }
    return out;
}

using Lines = std::vector<std::string>;

class ParameterFileTest : public ::testing::Test {
protected:
    ParameterFileTest() {
        folder = std::filesystem::path(::testing::TempDir()) /
                 (std::string("sheet_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::create_directories(folder);
    }
    ~ParameterFileTest() override {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }
    std::filesystem::path folder;
};

} // namespace

TEST(ParameterSheet, ReadsNamesValuesAndUnits) {
    EXPECT_EQ(Read("Name,Value,Unit\nwidth,40,mm\r\ndepth,3,in\nangle,30,deg\nhalf,width / 2,\n"),
              (Lines{"width=40", "depth=76.2", "angle=30", "half=width / 2"}));
    // Without a heading, and with the unit in the same cell
    EXPECT_EQ(Read("width,40\nlength,1.5 m\nturn,\"5\"\"\"\n"), (Lines{"width=40", "length=1500", "turn=127"}));
    // Other columns, other order, remarks and empty lines
    EXPECT_EQ(Read("\xEF\xBB\xBFUnit,Remark,Value,Name\ncm,\"wide, not deep\",4,width\n,,,\n,x,1,# off\nmm,,=2*3,b\n"),
              (Lines{"width=40", "b=2*3"}));
}

TEST(ParameterSheet, ReadsPoints) {
    const auto points = [](const char* text) { return PointsFromSheet(ReadCsv(text).value); };
    const auto plain = points("1,2\n\n# a remark\n3.5,-4\n");
    ASSERT_TRUE(plain.ok) << plain.error;
    ASSERT_EQ(plain.value.size(), 2u);
    EXPECT_DOUBLE_EQ(plain.value[1].u, 3.5);
    EXPECT_DOUBLE_EQ(plain.value[1].v, -4.0);
    const auto inches = points("in;;\nNo;Y;X\n1;2;0,5\n");
    ASSERT_TRUE(inches.ok) << inches.error;
    EXPECT_DOUBLE_EQ(inches.value.front().u, 12.7);
    EXPECT_DOUBLE_EQ(inches.value.front().v, 50.8);
    EXPECT_NE(points("1,2\n3\n").error.find("Row 2"), std::string::npos);
    EXPECT_FALSE(points("a,b\n").ok);
}

TEST(ParameterSheet, ReadsFilesWithDecimalCommas) {
    EXPECT_EQ(Read("Name;Value;Unit\nwidth;12,5;mm\nmost;max(width, 3);\n"), (Lines{"width=12.5", "most=max(width, 3)"}));
    EXPECT_EQ(Read("sep=;\nwidth;12,5\n"), (Lines{"width=12.5"}));
    EXPECT_EQ(Read("width;12,5\n"), (Lines{"width=12.5"}));
    EXPECT_EQ(Read("width\t12,5\n"), (Lines{"width=12.5"}));
}

TEST(ParameterSheet, SaysWhichRowIsWrong) {
    const auto expect = [](std::string_view csv, const char* part) {
        const auto lines = Read(csv);
        ASSERT_EQ(lines.size(), 1u) << csv;
        EXPECT_NE(lines[0].find(part), std::string::npos) << lines[0];
    };
    expect("", "no parameters");
    expect("Name,Value\nwidth,\n", "Row 2: the value is missing");
    expect("width,4\nwall thickness,3\n", "Row 2: 'wall thickness' cannot be a name");
    expect("width,4\nWidth,5\n", "Row 2: 'Width' is already in row 1");
    expect("width,4,parsec\n", "'parsec' is not known");
    expect("width,4 mm,in\n", "different units");
    expect("width,4\nhalf,width / 2,in\n", "Row 2: a formula gives millimeters");
    expect("width,\"12,5\"\n", "write 12.5 with a point");
    expect("width,\"4\n", "never closed");
    expect(std::string_view("\xFF\xFEw\0i\0", 6), "CSV UTF-8");
}

TEST(ParameterSheet, OnlyChangedParametersAreSet) {
    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameter("Width", "40").ok);
    ASSERT_TRUE(session.SetGlobalParameter("Other", "7").ok);
    const auto same = ChangedParameters(session.ListGlobalParameters(), {{"width", "40"}});
    EXPECT_TRUE(same.empty());
    const auto changed = ChangedParameters(session.ListGlobalParameters(), {{"WIDTH", "50"}, {"new", "1"}});
    ASSERT_EQ(changed.size(), 2u);
    EXPECT_EQ(changed[0].name, "Width");
}

TEST(ParameterSheet, SeveralParametersAreOneUndoStep) {
    DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
    box.formulas = {{"dx", "a"}};
    ASSERT_TRUE(session.SetGlobalParameter("a", "10").ok);
    const auto body = session.AddFeature(box).affectedBodyIds.at(0);

    // "a" comes before what it needs.
    const auto set = session.SetGlobalParameters({{"a", "b * 2"}, {"b", "c + 1"}, {"c", "9"}});
    ASSERT_TRUE(set.ok) << set.error;
    EXPECT_NEAR(session.GetBodyVolume(body).value, 2000.0, 1.0e-6);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListGlobalParameters().size(), 1u);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 1000.0, 1.0e-6);

    // One wrong value changes nothing at all.
    EXPECT_FALSE(session.SetGlobalParameters({{"d", "5"}, {"a", "nonsense +"}}).ok);
    const auto wrong = session.SetGlobalParameters({{"a", "z * 2"}, {"z", "wide"}});
    EXPECT_EQ(wrong.error.find("z: Undefined symbol"), 0u) << wrong.error;   // Names the cause, not "a"
    EXPECT_FALSE(session.SetGlobalParameters({{"d", "5"}, {"a", "-3"}}).ok); // No box is that wide.
    EXPECT_EQ(session.ListGlobalParameters().size(), 1u);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 1000.0, 1.0e-6);
}

TEST_F(ParameterFileTest, WritesFilesThatItCanRead) {
    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameters({{"width", "40.5"}, {"half", "max(width, 3) / 2"}}).ok);
    std::vector<const char*> names{"sizes.csv"};
    if (CanUseExcelFiles()) {
        names.push_back("sizes.xlsx");
        names.push_back(
            "Gr\xC3\xB6\xC3\x9F"
            "en.XLSX");
    }
    for (const char* name : names) {
        const auto file = folder / std::filesystem::path(reinterpret_cast<const char8_t*>(name));
        const auto written = WriteParameterSheet(session.ListGlobalParameters(), file);
        ASSERT_TRUE(written) << name << written.error;
        ASSERT_TRUE(std::filesystem::exists(file)) << name;
        const auto read = ReadParameterSheet(file);
        ASSERT_TRUE(read) << name << ": " << read.error;
        EXPECT_EQ(read.value.size(), 2u);
        EXPECT_TRUE(ChangedParameters(session.ListGlobalParameters(), read.value).empty()) << name;
    }
    EXPECT_FALSE(WriteParameterSheet({}, folder / "missing" / "sizes.csv"));
    EXPECT_FALSE(ReadParameterSheet(folder / "missing.csv"));
}

#ifdef SPARK3D_HAS_EXCEL
TEST_F(ParameterFileTest, ExcelFileNamesNoPerson) {
    const auto file = folder / "sizes.xlsx";
    ASSERT_TRUE(WriteParameterSheet({}, file));
    OpenXLSX::XLDocument book(file.string());
    EXPECT_EQ(book.property(OpenXLSX::XLProperty::Creator), "Spark Designer");
    EXPECT_EQ(book.property(OpenXLSX::XLProperty::LastModifiedBy), "Spark Designer");
}

TEST_F(ParameterFileTest, ReadsTheResultsOfExcelFormulas) {
    const auto file = folder / "sizes.xlsx";
    OpenXLSX::XLDocument book;
    book.create(file.string(), OpenXLSX::XLForceOverwrite);
    book.workbook().addWorksheet("parameters"); // Not the first sheet
    auto sheet = book.workbook().worksheet("parameters");
    sheet.cell("A2").value() = "width";
    sheet.cell("B2").value() = 12.5;
    sheet.cell("C2").value() = "cm";
    sheet.cell("A3").value() = "half";
    sheet.cell("B3").formula() = "B2/2";
    sheet.cell("B3").value() = 6.25; // The result, as Excel saves it
    book.save();
    const auto read = ReadParameterSheet(file);
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.size(), 2u);
    EXPECT_EQ(read.value[0].expression, "125");
    EXPECT_EQ(read.value[1].expression, "6.25");

    sheet.cell("A4").value() = "third";
    sheet.cell("B4").formula() = "B2/3";
    sheet.cell("B4").value().clear();
    book.save();
    book.close();
    EXPECT_NE(ReadParameterSheet(file).error.find("Row 4: a formula has no result"), std::string::npos)
        << ReadParameterSheet(file).error;
}

TEST_F(ParameterFileTest, RefusesWhatOnlyLooksLikeExcel) {
    const auto file = folder / "sizes.xlsx";
    std::ofstream(file) << "width,40\n";
    EXPECT_FALSE(ReadParameterSheet(file));
    std::ofstream(file, std::ios::trunc) << "";
    EXPECT_FALSE(ReadParameterSheet(file));
}

TEST_F(ParameterFileTest, ExcelCellWithoutAddressIsAnError) {
    const auto file = folder / "sizes.xlsx";
    ASSERT_TRUE(WriteParameterSheet({{"Width", "12.5", 12.5, true, {}}}, file).ok);
    std::ostringstream bytes;
    bytes << std::ifstream(file, std::ios::binary).rdbuf();
    const std::string whole = bytes.str();
    const auto good = spark3d::package::Reader::Open(whole);
    ASSERT_TRUE(good);
    std::vector<spark3d::package::Entry> entries;
    for (const char* name : {"[Content_Types].xml", "_rels/.rels", "docProps/app.xml", "docProps/core.xml", "xl/_rels/workbook.xml.rels",
                             "xl/sharedStrings.xml", "xl/styles.xml", "xl/theme/theme1.xml", "xl/workbook.xml", "xl/worksheets/sheet1.xml"}) {
        if (auto data = good->Read(name)) {
            entries.push_back({name, *std::move(data)});
        }
    }
    const auto save = [&] { std::ofstream(file, std::ios::binary | std::ios::trunc) << spark3d::package::Write(entries).value(); };
    save();
    ASSERT_TRUE(ReadParameterSheet(file).ok) << ReadParameterSheet(file).error;
    std::string& sheet = entries.back().data;
    const std::size_t address = sheet.find("r=\"B2\"");
    ASSERT_NE(address, std::string::npos);
    sheet.replace(address, 6, "r=\"b?\"");
    save();
    EXPECT_FALSE(ReadParameterSheet(file));
}

TEST_F(ParameterFileTest, ExcelFileThatSaysItIsHugeIsAnError) {
    const auto file = folder / "sizes.xlsx";
    ASSERT_TRUE(WriteParameterSheet({{"Width", "12.5", 12.5, true, {}}}, file).ok);
    std::ostringstream read;
    read << std::ifstream(file, std::ios::binary).rdbuf();
    std::string bytes = read.str();
    const std::size_t entry = bytes.find("PK\x01\x02");
    ASSERT_NE(entry, std::string::npos);
    bytes[entry + 27] = '\x60'; // The unpacked size of the first entry, now 1.6 GB
    std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
    EXPECT_FALSE(ReadParameterSheet(file));
}
#endif
