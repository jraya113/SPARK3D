#include "spark3d/rocketry/parts_catalog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>

namespace spark3d::rocketry {

namespace {

constexpr std::array<std::string_view, 5> kKinds{"nose", "tube", "transition", "lug", "parachute"};
constexpr std::size_t kTexts = 4;
constexpr std::size_t kNumbers = 11;
constexpr int kShapes = 6;

/// The cells of one line. A cell in quotes may hold commas, and doubled quotes.
std::vector<std::string> Cells(std::string_view line) {
    std::vector<std::string> cells(1);
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                cells.back() += '"';
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (c == ',' && !quoted) {
            cells.emplace_back();
        } else {
            cells.back() += c;
        }
    }
    return cells;
}

std::optional<double> ToNumber(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> value) || !(in >> std::ws).eof() || !std::isfinite(value) || value < 0.0) {
        return std::nullopt;
    }
    return value;
}

std::optional<CatalogPart> ToPart(const std::vector<std::string>& cells) {
    const auto kind = std::ranges::find(kKinds, cells.front());
    if (cells.size() != kTexts + kNumbers || kind == kKinds.end()) {
        return std::nullopt;
    }
    std::array<double, kNumbers> n{};
    for (std::size_t i = 0; i < kNumbers; ++i) {
        const auto value = ToNumber(cells[kTexts + i]);
        if (!value) {
            return std::nullopt;
        }
        n[i] = *value;
    }
    if (n[0] >= kShapes) {
        return std::nullopt;
    }
    constexpr double kMm = 0.001;
    CatalogPart part;
    part.kind = static_cast<CatalogKind>(kind - kKinds.begin());
    part.maker = cells[1];
    part.number = cells[2];
    part.description = cells[3];
    part.shape = static_cast<NoseShape>(static_cast<int>(n[0]));
    part.length = kMm * n[1];
    part.foreDiameter = kMm * n[2];
    if (part.kind == CatalogKind::Parachute) {
        part.dragCoefficient = n[3];
    } else {
        part.aftDiameter = kMm * n[3];
    }
    part.wallThickness = kMm * n[4];
    part.foreShoulderLength = kMm * n[5];
    part.aftShoulderLength = kMm * n[6];
    part.foreShoulderDiameter = kMm * n[7];
    part.aftShoulderDiameter = kMm * n[8];
    part.density = n[9];
    part.mass = 0.001 * n[10];
    return part;
}

} // namespace

PartsCatalog ReadPartsCatalog(std::string_view csv) {
    PartsCatalog catalog;
    int number = 0;
    while (!csv.empty()) {
        const auto end = std::min(csv.find('\n'), csv.size());
        std::string_view line = csv.substr(0, end);
        csv.remove_prefix(std::min(end + 1, csv.size()));
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (++number == 1 || line.empty()) { // The first line names the columns.
            continue;
        }
        if (auto part = ToPart(Cells(line))) {
            catalog.parts.push_back(std::move(*part));
        } else {
            catalog.problems.push_back("Line " + std::to_string(number) + " can't be read.");
        }
    }
    return catalog;
}

} // namespace spark3d::rocketry
