#include "spark3d/simulation/fatigue.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <locale>
#include <sstream>
#include <string>

namespace spark3d::simulation {

namespace {

constexpr std::size_t kMostValues = 200000;

/// Only the values where the load turns around, with the first and the last one.
std::vector<double> TurningPoints(const std::vector<double>& history) {
    std::vector<double> out;
    for (const double value : history) {
        if (!out.empty() && value == out.back()) {
            continue;
        }
        if (out.size() >= 2 && (out.back() - out[out.size() - 2]) * (value - out.back()) > 0.0) {
            out.back() = value;
        } else {
            out.push_back(value);
        }
    }
    return out;
}

/// Not from_chars, which has no decimal numbers on some systems.
bool ToNumber(std::string_view word, double& value) {
    std::istringstream in{std::string(word)};
    in.imbue(std::locale::classic());
    return in >> value && in.peek() == std::istringstream::traits_type::eof() && std::isfinite(value);
}

} // namespace

std::vector<LoadSwing> CountRainflow(const std::vector<double>& history) {
    std::vector<LoadSwing> found;
    const auto take = [&found](double a, double b, double count) { found.push_back({std::abs(a - b), 0.5 * (a + b), count}); };
    std::vector<double> open; // The points that have not found their pair
    for (const double point : TurningPoints(history)) {
        open.push_back(point);
        while (open.size() >= 3) {
            const std::size_t last = open.size() - 1;
            const double newest = std::abs(open[last] - open[last - 1]);
            const double before = std::abs(open[last - 1] - open[last - 2]);
            if (newest < before) {
                break;
            }
            if (open.size() == 3) { // It has the starting point, so it only counts half.
                take(open[0], open[1], 0.5);
                open.erase(open.begin());
            } else {
                take(open[last - 2], open[last - 1], 1.0);
                open.erase(open.end() - 3, open.end() - 1);
            }
        }
    }
    for (std::size_t i = 1; i < open.size(); ++i) {
        take(open[i - 1], open[i], 0.5);
    }
    std::ranges::sort(found, [](const LoadSwing& a, const LoadSwing& b) { return a.range != b.range ? a.range < b.range : a.mean < b.mean; });
    std::vector<LoadSwing> joined;
    for (const auto& swing : found) {
        if (!joined.empty() && joined.back().range == swing.range && joined.back().mean == swing.mean) {
            joined.back().count += swing.count;
        } else {
            joined.push_back(swing);
        }
    }
    return joined;
}

std::vector<LoadSwing> SwingsOf(const FatigueSettings& settings) {
    switch (settings.cycle) {
    case LoadCycle::OnAndOff: return {{1.0, 0.5, 1.0}};
    case LoadCycle::BackAndForth: return {{2.0, 0.0, 1.0}};
    case LoadCycle::Ratio: return {{1.0 - settings.ratio, 0.5 * (1.0 + settings.ratio), 1.0}};
    case LoadCycle::History: break;
    }
    if (settings.history.empty()) {
        return {};
    }
    auto turned = settings.history;
    std::ranges::rotate(turned, std::ranges::max_element(turned));
    turned.push_back(turned.front());
    return CountRainflow(turned);
}

kernel::Result<std::vector<double>> ReadHistory(std::string_view text) {
    using Out = kernel::Result<std::vector<double>>;
    constexpr std::string_view between = " \t\r\n,;";
    std::vector<double> values;
    while (true) {
        const auto start = text.find_first_not_of(between);
        if (start == std::string_view::npos) {
            break;
        }
        text.remove_prefix(start);
        const auto word = text.substr(0, text.find_first_of(between));
        double value = 0.0;
        if (!ToNumber(word, value)) {
            return Out::Failure("\"" + std::string(word.substr(0, 20)) + "\" is not a number");
        }
        values.push_back(value);
        if (values.size() > kMostValues) {
            return Out::Failure("The load history has more than " + std::to_string(kMostValues) + " values");
        }
        text.remove_prefix(word.size());
    }
    if (values.size() < 2 || std::ranges::all_of(values, [&values](double v) { return v == values.front(); })) {
        return Out::Failure("The load history needs at least two different values");
    }
    return Out::Success(std::move(values));
}

} // namespace spark3d::simulation
