#include "ifc_text.hpp"

#include "step_file.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <cmath>

namespace spark3d::bim {

std::string StepReal(double value) {
    if (!std::isfinite(value)) {
        value = 0.0;
    }
    if (std::abs(value) < 1e6) {
        value = std::round(value * 1e9) / 1e9 + 0.0; // Without the noise of a subtraction, and without -0
    }
    std::array<char, 40> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string out(buffer.data(), error == std::errc{} ? end : buffer.data());
    const auto exponent = out.find('e');
    if (out.find('.') == std::string::npos) {
        out.insert(exponent == std::string::npos ? out.size() : exponent, ".");
    }
    if (const auto at = out.find('e'); at != std::string::npos) {
        out[at] = 'E';
    }
    return out;
}

std::string Ref(int id) {
    return "#" + std::to_string(id);
}

std::string Refs(const std::vector<int>& ids) {
    std::string out = "(";
    for (const int id : ids) {
        out += (out.size() > 1 ? "," : "") + Ref(id);
    }
    return out + ")";
}

std::string OptionalText(const std::string& text) {
    return text.empty() ? "$" : StepText(text);
}

std::string Now() {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now());
    const auto day = floor<days>(now);
    const year_month_day date{day};
    const hh_mm_ss time{now - day};
    const auto two = [](long long value) { return (value < 10 ? "0" : "") + std::to_string(value); };
    return std::to_string(static_cast<int>(date.year())) + "-" + two(static_cast<unsigned>(date.month())) + "-" +
           two(static_cast<unsigned>(date.day())) + "T" + two(time.hours().count()) + ":" + two(time.minutes().count()) + ":" +
           two(time.seconds().count());
}

} // namespace spark3d::bim
