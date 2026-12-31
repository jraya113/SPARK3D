#include "spark3d/document/parameter_sheet.hpp"

#include "excel_file.hpp"
#include "parameter_sheet_text.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <locale>
#include <map>
#include <numbers>
#include <sstream>
#include <utility>

namespace spark3d::document {

namespace {

constexpr std::size_t kMostParameters = 2000;
constexpr std::uintmax_t kLargestFile = 20'000'000;
constexpr const char* kSheetName = "Parameters";

bool IsDigit(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

bool IsLetter(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0;
}

struct Unit {
    std::string_view name;
    double factor;
};

constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;
constexpr std::array kUnits{
    Unit{"mm", 1.0},
    Unit{"cm", 10.0},
    Unit{"m", 1000.0},
    Unit{"um", 0.001},
    Unit{"\xC2\xB5m", 0.001},
    Unit{"in", 25.4},
    Unit{"inch", 25.4},
    Unit{"inches", 25.4},
    Unit{"\"", 25.4},
    Unit{"ft", 304.8},
    Unit{"deg", 1.0},
    Unit{"degree", 1.0},
    Unit{"degrees", 1.0},
    Unit{"\xC2\xB0", 1.0},
    Unit{"\xB0", 1.0},
    Unit{"rad", kDegreesPerRadian},
    Unit{"ul", 1.0},
    Unit{"-", 1.0},
    Unit{"", 1.0},
};

std::optional<double> UnitFactor(std::string_view unit) {
    const std::string name = ToLower(std::string(unit));
    const auto it = std::find_if(kUnits.begin(), kUnits.end(), [&](const Unit& u) { return u.name == name; });
    return it == kUnits.end() ? std::nullopt : std::optional(it->factor);
}

/// "12,5" as "12.5". Leaves everything else alone, such as the comma in "max(a, b)".
std::string WithPoint(std::string_view text) {
    std::string out(text);
    if (std::count(out.begin(), out.end(), ',') == 1 && out.find_first_not_of("0123456789,+-eE") == std::string::npos) {
        std::replace(out.begin(), out.end(), ',', '.');
    }
    return out;
}

bool IsUsableName(std::string_view name) {
    return !name.empty() && (IsLetter(name.front()) || name.front() == '_') &&
           std::all_of(name.begin(), name.end(), [](char c) { return IsLetter(c) || IsDigit(c) || c == '_' || c == '.'; });
}

struct Columns {
    std::size_t name = 0;
    std::size_t value = 1;
    std::size_t unit = 2;
};

/// The columns that a heading names, or nothing when the row is not a heading.
std::optional<Columns> ReadHeading(const std::vector<std::string>& row) {
    const auto find = [&row](std::initializer_list<std::string_view> names) -> std::optional<std::size_t> {
        for (const auto name : names) {
            for (std::size_t column = 0; column < row.size(); ++column) {
                if (ToLower(std::string(CellAt(row, column))) == name) {
                    return column;
                }
            }
        }
        return std::nullopt;
    };
    const auto name = find({"name", "parameter", "parameter name"});
    const auto value = find({"value", "formula", "expression", "equation", "size"});
    if (!name || !value) {
        return std::nullopt;
    }
    return Columns{*name, *value, find({"unit", "units", "unit/type"}).value_or(row.size())};
}

std::string QuotedForCsv(const std::string& text) {
    if (text.find_first_of(",\"\r\n") == std::string::npos) {
        return text;
    }
    std::string out = "\"";
    for (const char c : text) {
        out += c;
        if (c == '"') {
            out += c;
        }
    }
    return out + '"';
}

/// The separator that the first line with one uses most, outside quotes.
char FindSeparator(std::string_view text) {
    std::map<char, int> count;
    bool quoted = false;
    for (const char c : text) {
        if (c == '"') {
            quoted = !quoted;
        } else if (!quoted && (c == ',' || c == ';' || c == '\t')) {
            ++count[c];
        } else if (!quoted && c == '\n' && !count.empty()) {
            break;
        }
    }
    // "width;12,5" has as many commas as semicolons.
    for (const char c : {'\t', ';'}) {
        if (count.contains(c) && count[c] >= count[',']) {
            return c;
        }
    }
    return ',';
}

bool IsExcel(const std::filesystem::path& file) {
    const auto suffix = file.extension().u8string(); // string() can fail on Windows
    const std::string name = ToLower({suffix.begin(), suffix.end()});
    return name == ".xlsx" || name == ".xlsm";
}

} // namespace

std::string_view Trimmed(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r\n";
    const auto first = text.find_first_not_of(kSpaces);
    return first == std::string_view::npos ? std::string_view()
                                           : text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}


std::string_view CellAt(const std::vector<std::string>& row, std::size_t column) {
    return column < row.size() ? Trimmed(row[column]) : std::string_view();
}


kernel::Result<std::string> FormulaOf(std::string_view value, std::string_view unit, bool decimalComma) {
    using Out = kernel::Result<std::string>;
    if (value.starts_with('=')) {
        value = Trimmed(value.substr(1));
    }
    if (value == "TRUE" || value == "FALSE") {
        return Out::Failure("TRUE and FALSE cannot be used as a value");
    }
    if (value.empty()) {
        return Out::Failure("the value is missing");
    }
    const auto factor = UnitFactor(unit);
    if (!factor) {
        return Out::Failure("the unit '" + std::string(unit) + "' is not known. Use mm, cm, m, in, ft, deg or rad");
    }
    std::string text = decimalComma ? WithPoint(value) : std::string(value);
    if (const auto number = ParseNumber(text)) {
        return Out::Success(NumberText(*number * *factor));
    }
    if (ParseNumber(WithPoint(text))) {
        return Out::Failure("write " + WithPoint(text) + " with a point");
    }
    // A number with its unit in the same cell, such as "3 in"
    const auto end = text.find_last_of("0123456789.");
    if (end != std::string::npos && end + 1 < text.size()) {
        const auto own = Trimmed(std::string_view(text).substr(end + 1));
        const auto number = ParseNumber(Trimmed(std::string_view(text).substr(0, end + 1)));
        if (const auto ownFactor = UnitFactor(own); number && ownFactor) {
            if (!unit.empty() && ToLower(std::string(unit)) != ToLower(std::string(own))) {
                return Out::Failure("the value and the unit column have different units");
            }
            return Out::Success(NumberText(*number * *ownFactor));
        }
    }
    if (*factor != 1.0) {
        return Out::Failure("a formula gives millimeters or degrees, so leave the unit '" + std::string(unit) + "' out");
    }
    return Out::Success(std::move(text));
}


std::string ToLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(c < 128 ? std::tolower(c) : c); });
    return text;
}

std::string NumberText(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(12);
    out << (value == 0.0 ? 0.0 : value); // Not "-0"
    return out.str();
}

std::optional<double> ParseNumber(std::string_view text) {
    if (text.empty() || text.find_first_not_of("0123456789.+-eE") != std::string_view::npos) {
        return std::nullopt;
    }
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> value) || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

kernel::Result<SheetCells> ReadCsv(std::string_view text) {
    using Out = kernel::Result<SheetCells>;
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    if (text.find('\0') != std::string_view::npos || text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) {
        return Out::Failure("This is not a CSV text file. In Excel, save it as CSV UTF-8");
    }
    char separator = FindSeparator(text);
    if (text.starts_with("sep=") && text.size() > 4) { // Excel's own way to say it
        separator = text[4];
        text.remove_prefix(std::min(text.find('\n'), text.size() - 1) + 1);
    }

    SheetCells cells;
    cells.decimalComma = separator != ',';
    std::vector<std::string> row;
    std::string field;
    bool quoted = false;
    const auto endRow = [&]() {
        row.push_back(std::move(field));
        field.clear();
        cells.rows.push_back(std::move(row));
        row.clear();
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c != '"') {
                field += c;
            } else if (i + 1 < text.size() && text[i + 1] == '"') {
                field += text[++i];
            } else {
                quoted = false;
            }
        } else if (c == '"' && Trimmed(field).empty()) {
            field.clear();
            quoted = true;
        } else if (c == separator) {
            row.push_back(std::move(field));
            field.clear();
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            endRow();
        } else {
            field += c;
        }
    }
    if (quoted) {
        return Out::Failure("A quotation mark is never closed");
    }
    if (!field.empty() || !row.empty()) {
        endRow();
    }
    return Out::Success(std::move(cells));
}

kernel::Result<std::vector<ParameterInput>> ParametersFromSheet(const SheetCells& cells) {
    using Out = kernel::Result<std::vector<ParameterInput>>;
    std::vector<ParameterInput> found;
    std::map<std::string, std::size_t> rowOf;
    Columns columns;
    bool isFirst = true;
    for (std::size_t i = 0; i < cells.rows.size(); ++i) {
        const auto& row = cells.rows[i];
        if (std::all_of(row.begin(), row.end(), [](const auto& cell) { return Trimmed(cell).empty(); })) {
            continue;
        }
        if (std::exchange(isFirst, false)) {
            if (const auto heading = ReadHeading(row)) {
                columns = *heading;
                continue;
            }
        }
        const std::string name(CellAt(row, columns.name));
        if (name.empty() || name.front() == '#') {
            continue;
        }
        const std::string where = "Row " + std::to_string(i + 1) + ": ";
        if (!IsUsableName(name)) {
            return Out::Failure(where + "'" + name + "' cannot be a name. Use letters, digits and _, and start with a letter");
        }
        if (const auto [it, isNew] = rowOf.emplace(ToLower(name), i + 1); !isNew) {
            return Out::Failure(where + "'" + name + "' is already in row " + std::to_string(it->second));
        }
        auto formula = FormulaOf(CellAt(row, columns.value), CellAt(row, columns.unit), cells.decimalComma);
        if (!formula) {
            return Out::Failure(where + formula.error);
        }
        found.push_back({name, std::move(formula.value)});
        if (found.size() > kMostParameters) {
            return Out::Failure("The sheet has more than " + std::to_string(kMostParameters) + " parameters");
        }
    }
    if (found.empty()) {
        return Out::Failure("The sheet has no parameters. Put names in the first column and values in the second");
    }
    return Out::Success(std::move(found));
}

std::vector<ParameterInput> ChangedParameters(const std::vector<GlobalParameter>& current,
                                              std::vector<ParameterInput> wanted) {
    std::map<std::string, const GlobalParameter*> known;
    for (const auto& parameter : current) {
        known.emplace(ToLower(parameter.name), &parameter);
    }
    std::erase_if(wanted, [&](ParameterInput& input) {
        const auto it = known.find(ToLower(input.name));
        if (it == known.end()) {
            return false;
        }
        input.name = it->second->name;
        return input.expression == it->second->expression;
    });
    return wanted;
}

kernel::Result<std::vector<kernel::Vec2>> PointsFromSheet(const SheetCells& cells) {
    using Out = kernel::Result<std::vector<kernel::Vec2>>;
    constexpr std::size_t kMostPoints = 5000;
    std::array<std::size_t, 2> columns{0, 1};
    std::string unit;
    std::vector<kernel::Vec2> points;
    for (std::size_t i = 0; i < cells.rows.size(); ++i) {
        const auto& row = cells.rows[i];
        const auto isEmpty = [](const std::string& cell) { return Trimmed(cell).empty(); };
        if (std::all_of(row.begin(), row.end(), isEmpty) || CellAt(row, 0).starts_with('#')) {
            continue;
        }
        const auto number = [&](std::size_t column) -> std::optional<double> {
            const auto text = FormulaOf(CellAt(row, columns[column]), unit, cells.decimalComma);
            return text.ok ? ParseNumber(text.value) : std::nullopt;
        };
        const auto u = number(0);
        const auto v = number(1);
        if (u && v) {
            if (points.size() == kMostPoints) {
                return Out::Failure("There are more than 5000 points in this file");
            }
            points.push_back({*u, *v});
            continue;
        }
        if (!points.empty()) {
            return Out::Failure("Row " + std::to_string(i + 1) + " has no two numbers");
        }
        // Before the first point: a heading, or the unit
        for (std::size_t column = 0; column < row.size(); ++column) {
            const std::string text = ToLower(std::string(CellAt(row, column)));
            if (text == "x" || text == "y") {
                columns[text == "x" ? 0 : 1] = column;
            } else if (!text.empty() && UnitFactor(text)) {
                unit = text;
            }
        }
    }
    return points.empty() ? Out::Failure("There are no points in this file. Put X in the first column and Y in the second")
                          : Out::Success(std::move(points));
}

kernel::Result<std::vector<kernel::Vec2>> ReadPointSheet(const std::filesystem::path& file) {
    const auto cells = ReadCells(file, "Points");
    return cells.ok ? PointsFromSheet(cells.value) : kernel::Result<std::vector<kernel::Vec2>>::Failure(cells.error);
}

bool CanUseExcelFiles() noexcept {
#ifdef SPARK3D_HAS_EXCEL
    return true;
#else
    return false;
#endif
}

kernel::Result<SheetCells> ReadCells(const std::filesystem::path& file, [[maybe_unused]] std::string_view preferredSheet) {
    using Out = kernel::Result<SheetCells>;
    std::error_code problem;
    if (const auto size = std::filesystem::file_size(file, problem); problem) {
        return Out::Failure("The file cannot be read");
    } else if (size > kLargestFile) {
        return Out::Failure("The file is too large for a table of parameters");
    }
    if (IsExcel(file)) {
#ifdef SPARK3D_HAS_EXCEL
        return ReadExcel(file, preferredSheet);
#else
        return Out::Failure("This device can only read CSV files");
#endif
    }
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (!in.is_open() || in.bad()) {
        return Out::Failure("The file cannot be read");
    }
    return ReadCsv(text);
}

kernel::Result<bool> WriteCells(const std::vector<std::vector<std::string>>& rows, const std::filesystem::path& file,
                                [[maybe_unused]] const std::string& sheet, [[maybe_unused]] const std::set<std::size_t>& texts) {
    using Out = kernel::Result<bool>;
    if (IsExcel(file)) {
#ifdef SPARK3D_HAS_EXCEL
        std::vector<std::vector<ExcelCell>> cells;
        for (const auto& row : rows) {
            auto& to = cells.emplace_back();
            for (const auto& text : row) {
                const auto number = texts.contains(to.size()) ? std::nullopt : ParseNumber(text);
                to.push_back({text, number.has_value(), number.value_or(0.0)});
            }
        }
        return WriteExcel(cells, file, sheet);
#else
        return Out::Failure("This device can only write CSV files");
#endif
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    for (const auto& row : rows) {
        for (std::size_t column = 0; column < row.size(); ++column) {
            out << (column == 0 ? "" : ",") << QuotedForCsv(row[column]);
        }
        out << "\r\n";
    }
    out.close();
    return out ? Out::Success(true) : Out::Failure("The file cannot be written. Close it in other programs, or choose another folder");
}

kernel::Result<std::vector<ParameterInput>> ReadParameterSheet(const std::filesystem::path& file) {
    const auto cells = ReadCells(file, kSheetName);
    return cells ? ParametersFromSheet(cells.value) : kernel::Result<std::vector<ParameterInput>>::Failure(cells.error);
}

kernel::Result<bool> WriteParameterSheet(const std::vector<GlobalParameter>& parameters,
                                         const std::filesystem::path& file) {
    std::vector<std::vector<std::string>> rows{{"Name", "Value", "Unit"}};
    for (const auto& parameter : parameters) {
        rows.push_back({parameter.name, parameter.expression, ""});
    }
    return WriteCells(rows, file, kSheetName);
}

} // namespace spark3d::document
