#include "spark3d/aircraft/airfoil.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <numbers>
#include <optional>
#include <sstream>

namespace spark3d::aircraft {

namespace {

using Out = kernel::Result<Airfoil>;
using Points = std::vector<kernel::Vec2>;

std::optional<kernel::Vec2> ReadPoint(const std::string& line) {
    std::istringstream in(line);
    in.imbue(std::locale::classic());
    kernel::Vec2 at;
    std::string rest;
    if (!(in >> at.u >> at.v) || in >> rest || !std::isfinite(at.u) || !std::isfinite(at.v)) {
        return std::nullopt;
    }
    return at;
}

std::string Trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r");
    const auto last = text.find_last_not_of(" \t\r");
    return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
}

/// Moves and scales the points so that the chord runs from (0, 0) to 1.
bool Normalize(Points& points) {
    const auto [front, back] =
        std::minmax_element(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.u < b.u; });
    const kernel::Vec2 nose = *front;
    const double chord = back->u - nose.u;
    if (chord < 1.0e-9) {
        return false;
    }
    for (auto& at : points) {
        at = {(at.u - nose.u) / chord, (at.v - nose.v) / chord};
    }
    return true;
}

double SignedArea(const Points& points) {
    double twice = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& a = points[i];
        const auto& b = points[(i + 1) % points.size()];
        twice += a.u * b.v - b.u * a.v;
    }
    return 0.5 * twice;
}

/// Height of the outline at `u`, on the part between two points.
double HeightAt(const Points& points, std::size_t first, std::size_t last, double u) {
    for (std::size_t i = first; i < last; ++i) {
        const auto& a = points[i];
        const auto& b = points[i + 1];
        if (std::min(a.u, b.u) <= u && u <= std::max(a.u, b.u)) {
            const double width = b.u - a.u;
            return std::abs(width) < 1.0e-12 ? a.v : a.v + (b.v - a.v) * (u - a.u) / width;
        }
    }
    return 0.0;
}

} // namespace

Out NacaAirfoil(std::string_view digits, int pointsPerSide) {
    if (digits.size() != 4 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return Out::Failure("A NACA airfoil needs four digits, such as 2412");
    }
    if (pointsPerSide < 8 || pointsPerSide > 500) {
        return Out::Failure("An airfoil needs 8 to 500 points on each side");
    }
    const double camber = (digits[0] - '0') / 100.0;
    const double camberAt = (digits[1] - '0') / 10.0;
    const double thickness = ((digits[2] - '0') * 10 + (digits[3] - '0')) / 100.0;
    if (thickness <= 0.0) {
        return Out::Failure("The last two digits give the thickness and can't be 00");
    }
    if ((camber > 0.0) != (camberAt > 0.0)) {
        return Out::Failure("The first two digits must both be 0, or neither of them");
    }

    Points top;
    Points bottom;
    for (int i = 0; i <= pointsPerSide; ++i) {
        // Closer together at both ends, where the outline bends most.
        const double x = 0.5 * (1.0 - std::cos(std::numbers::pi * i / pointsPerSide));
        const double half =
            5.0 * thickness * (0.2969 * std::sqrt(x) + x * (-0.1260 + x * (-0.3516 + x * (0.2843 - 0.1036 * x))));
        double line = 0.0;
        double slope = 0.0;
        if (camber > 0.0) {
            const double part = x < camberAt ? camberAt : 1.0 - camberAt;
            const double start = x < camberAt ? 0.0 : 1.0 - 2.0 * camberAt;
            line = camber / (part * part) * (start + 2.0 * camberAt * x - x * x);
            slope = 2.0 * camber / (part * part) * (camberAt - x);
        }
        const double angle = std::atan(slope);
        top.push_back({x - half * std::sin(angle), line + half * std::cos(angle)});
        bottom.push_back({x + half * std::sin(angle), line - half * std::cos(angle)});
    }
    Airfoil airfoil{"NACA " + std::string(digits), {top.rbegin(), top.rend()}};
    airfoil.points.insert(airfoil.points.end(), bottom.begin() + 1, bottom.end());
    return Out::Success(std::move(airfoil));
}

Out ReadAirfoil(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string line;
    std::string name;
    Points points;
    while (std::getline(in, line)) {
        line = Trimmed(line);
        if (line.empty()) {
            continue;
        }
        if (const auto at = ReadPoint(line)) {
            points.push_back(*at);
        } else if (points.empty() && name.empty()) {
            name = line;
        } else {
            return Out::Failure("This line of the airfoil file is not a pair of numbers: " + line.substr(0, 60));
        }
    }
    // The Lednicer layout starts with the number of points on the top and on the bottom.
    if (!points.empty() && points[0].u > 1.5 && points[0].v > 1.5) {
        const double topCount = points[0].u;
        const double bottomCount = points[0].v;
        points.erase(points.begin());
        if (topCount < 2.0 || topCount != std::floor(topCount) || bottomCount != std::floor(bottomCount) ||
            topCount + bottomCount != static_cast<double>(points.size())) {
            return Out::Failure("The airfoil file does not have as many points as it says");
        }
        const auto split = points.begin() + static_cast<std::ptrdiff_t>(topCount);
        std::reverse(points.begin(), split);
        if (std::hypot(split->u - (split - 1)->u, split->v - (split - 1)->v) < 1.0e-9) {
            points.erase(split);
        }
    }
    if (points.size() < 10) {
        return Out::Failure("The airfoil file has too few points");
    }
    if (points.size() > 2000) {
        return Out::Failure("The airfoil file has too many points");
    }
    if (!Normalize(points)) {
        return Out::Failure("The points of the airfoil have no width");
    }
    if (points.front().u < 0.9 || points.back().u < 0.9) {
        return Out::Failure("The points of the airfoil must start and end at the trailing edge");
    }
    const double area = SignedArea(points);
    if (std::abs(area) < 1.0e-4) {
        return Out::Failure("The points of the airfoil enclose no area");
    }
    if (area < 0.0) {
        std::reverse(points.begin(), points.end());
    }
    return Out::Success({name.empty() ? "Airfoil" : name, std::move(points)});
}

double MaxThickness(const Airfoil& airfoil) {
    const Points& points = airfoil.points;
    if (points.size() < 3) {
        return 0.0;
    }
    const auto nose = static_cast<std::size_t>(std::distance(
        points.begin(),
        std::min_element(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.u < b.u; })));
    double thickest = 0.0;
    for (int i = 1; i < 200; ++i) {
        const double u = i / 200.0;
        thickest = std::max(thickest, HeightAt(points, 0, nose, u) - HeightAt(points, nose, points.size() - 1, u));
    }
    return thickest;
}

} // namespace spark3d::aircraft
