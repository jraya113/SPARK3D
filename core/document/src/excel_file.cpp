#include "excel_file.hpp"

#include "parameter_sheet_text.hpp"
#include "spark3d/package/package.hpp"

#include <OpenXLSX.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::document {

namespace {

// A list of parameters is far smaller. The limits keep a wrong file from taking minutes.
constexpr std::uint32_t kMostRows = 5000;
constexpr std::uint16_t kMostColumns = 200;
constexpr std::uint64_t kMostUnpacked = 256U << 20U; // Bytes

/// OpenXLSX takes UTF-8 names on every system.
std::string Utf8Name(const std::filesystem::path& file) {
    const auto name = file.u8string();
    return {name.begin(), name.end()};
}

/// Such as "2026-12-22T10:41:49Z"
std::string TimeNow() {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now());
    const auto today = floor<days>(now);
    const year_month_day date{today};
    const hh_mm_ss time{now - today};
    std::ostringstream out;
    out << std::setfill('0') << static_cast<int>(date.year()) << '-' << std::setw(2) << static_cast<unsigned>(date.month())
        << '-' << std::setw(2) << static_cast<unsigned>(date.day()) << 'T' << std::setw(2) << time.hours().count() << ':'
        << std::setw(2) << time.minutes().count() << ':' << std::setw(2) << time.seconds().count() << 'Z';
    return out.str();
}

/// True for a formula that no spreadsheet program has calculated yet. Its value would read as 0.
bool HasNoResult(const OpenXLSX::XLCell& cell) {
    if (!cell.hasFormula()) {
        return false;
    }
    std::ostringstream xml;
    cell.print(xml);
    return xml.str().find("<v>") == std::string::npos;
}

/// The library's own columnCount() ends the program when a cell has no valid address, because it is noexcept.
std::uint16_t ColumnCount(const OpenXLSX::XLWorksheet& sheet, std::uint32_t rows) {
    std::uint16_t most = 0;
    for (std::uint32_t row = 1; row <= rows; ++row) {
        most = std::max(most, sheet.row(row).cellCount());
    }
    return most;
}

} // namespace

kernel::Result<SheetCells> ReadExcel(const std::filesystem::path& file, std::string_view preferredSheet) {
    using Out = kernel::Result<SheetCells>;
    constexpr const char* kUnreadable = "This is not an Excel file that Spark Designer can read, or another program is using it";
    try {
        std::ifstream in(file, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const auto zip = package::Reader::Open(bytes);
        if (!zip || zip->UnpackedSize() > kMostUnpacked) {
            return Out::Failure(kUnreadable);
        }
        OpenXLSX::XLDocument book;
        book.open(Utf8Name(file));
        const auto names = book.workbook().worksheetNames();
        if (names.empty()) {
            return Out::Failure("The file has no sheet with cells");
        }
        const auto named = std::find_if(names.begin(), names.end(),
                                        [&](const std::string& name) { return ToLower(name) == ToLower(std::string(preferredSheet)); });
        const auto sheet = book.workbook().worksheet(named == names.end() ? names.front() : *named);
        SheetCells cells;
        const auto rows = std::min(sheet.rowCount(), kMostRows);
        const auto columns = std::min(ColumnCount(sheet, rows), kMostColumns);
        for (std::uint32_t row = 1; row <= rows; ++row) {
            auto& texts = cells.rows.emplace_back();
            for (std::uint16_t column = 1; column <= columns; ++column) {
                const auto cell = sheet.findCell(row, column);
                if (cell.empty()) {
                    texts.emplace_back();
                    continue;
                }
                const auto where = "Row " + std::to_string(row) + ": ";
                if (HasNoResult(cell)) {
                    return Out::Failure(where + "a formula has no result yet. Open the file in Excel and save it");
                }
                const OpenXLSX::XLCellValue value = cell.value();
                switch (value.type()) {
                case OpenXLSX::XLValueType::Integer:
                case OpenXLSX::XLValueType::Float:
                    texts.push_back(NumberText(value.get<double>()));
                    break;
                case OpenXLSX::XLValueType::String:
                    texts.push_back(value.get<std::string>());
                    break;
                case OpenXLSX::XLValueType::Error:
                    return Out::Failure(where + "a formula of the spreadsheet has an error");
                case OpenXLSX::XLValueType::Boolean:
                    texts.emplace_back(value.get<bool>() ? "TRUE" : "FALSE");
                    break;
                case OpenXLSX::XLValueType::Empty:
                    texts.emplace_back();
                    break;
                }
            }
        }
        return Out::Success(std::move(cells));
    } catch (const std::exception&) {
        return Out::Failure(kUnreadable);
    }
}

kernel::Result<bool> WriteExcel(const std::vector<std::vector<ExcelCell>>& rows, const std::filesystem::path& file,
                                const std::string& sheetName) {
    try {
        OpenXLSX::XLDocument book;
        book.create(Utf8Name(file), OpenXLSX::XLForceOverwrite);
        // The library signs new files with the name of its author.
        book.setProperty(OpenXLSX::XLProperty::Creator, "Spark Designer");
        book.setProperty(OpenXLSX::XLProperty::LastModifiedBy, "Spark Designer");
        book.setProperty(OpenXLSX::XLProperty::Application, "Spark Designer");
        const auto now = TimeNow();
        book.setProperty(OpenXLSX::XLProperty::CreationDate, now);
        book.setProperty(OpenXLSX::XLProperty::ModificationDate, now);
        auto sheet = book.workbook().worksheet(1);
        sheet.setName(sheetName);
        for (std::size_t row = 0; row < rows.size(); ++row) {
            for (std::size_t column = 0; column < rows[row].size(); ++column) {
                const ExcelCell& from = rows[row][column];
                auto to = sheet.cell(static_cast<std::uint32_t>(row + 1), static_cast<std::uint16_t>(column + 1));
                if (from.isNumber) {
                    to.value() = from.number;
                } else if (!from.text.empty()) {
                    to.value() = from.text;
                }
            }
        }
        for (std::uint16_t column = 1; column <= rows.front().size(); ++column) {
            sheet.column(column).setWidth(24.0F);
        }
        book.save();
        book.close();
        return kernel::Result<bool>::Success(true);
    } catch (const std::exception&) {
        return kernel::Result<bool>::Failure("The file cannot be written. Close it in Excel, or choose another folder");
    }
}

} // namespace spark3d::document
