#include "program_text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::machining {

namespace {

constexpr int kDecimals = 3; // Of places, in mm

double Rounded(double value) {
    return std::round(value * 1000.0) / 1000.0;
}

} // namespace

std::string NumberText(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    const long long whole = std::llround(std::abs(value) * scale);
    const auto unit = static_cast<long long>(scale);
    std::string out = std::to_string(whole / unit);
    if (const long long rest = whole % unit; rest != 0) {
        std::string digits = std::to_string(rest);
        digits.insert(0, static_cast<std::size_t>(decimals) - digits.size(), '0');
        digits.erase(digits.find_last_not_of('0') + 1);
        out += "." + digits;
    }
    return value < 0.0 && whole != 0 ? "-" + out : out;
}

std::string PlainText(std::string_view text) {
    std::string out;
    for (const char c : text) {
        const bool isPlain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                             std::string_view(" -_.,+").find(c) != std::string_view::npos;
        if (isPlain) {
            out += c;
        } else if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) { // Once for a letter of several bytes
            out += '_';
        }
    }
    return out.substr(0, 60);
}

void ProgramText::Remark(std::string_view text) {
    Line("(" + PlainText(text) + ")");
}

void ProgramText::Line(std::string_view text) {
    text_ += text;
    text_ += '\n';
}

void ProgramText::Pause(double seconds) {
    if (seconds > 0.0) {
        Line("G4 P" + (machine_.pauseInMilliseconds ? NumberText(seconds * 1000.0, 0) : NumberText(seconds, 2)));
    }
}

void ProgramText::Start(std::string_view name, int zeroPoint) {
    if (const auto plain = PlainText(name); !plain.empty()) {
        Remark(plain);
    }
    Line("G21 G90 G17");
    Line("G40 G49 G80 G94");
    Line("G" + std::to_string(std::clamp(zeroPoint, 54, 59)));
    if (machine_.controller == Controller::LinuxCnc) {
        Line("G64 P0.005"); // Or else it rounds corners to keep its speed
    }
}

void ProgramText::Forget() {
    way_ = -1;
    x_.reset();
    y_.reset();
    z_.reset();
    feed_.reset();
}

void ProgramText::Put(char letter, double value, std::optional<double>& last, std::string& line) const {
    const double rounded = Rounded(value);
    if ((last && *last == rounded) || (letter == 'Z' && !hasHeights_)) {
        return;
    }
    last = rounded;
    line += (line.empty() ? "" : " ") + std::string(1, letter) + NumberText(rounded, kDecimals);
}

void ProgramText::Way(int code, std::string& line) {
    if (way_ != code) {
        way_ = code;
        line = "G" + std::to_string(code) + (line.empty() ? "" : " ") + line;
    }
}

void ProgramText::FastHeight(double z) {
    std::string line;
    Put('Z', z, z_, line);
    if (!line.empty()) {
        Way(0, line);
        Line(line);
    }
}

void ProgramText::Fast(double x, double y) {
    std::string line;
    Put('X', x, x_, line);
    Put('Y', y, y_, line);
    if (!line.empty()) {
        Way(0, line);
        Line(line);
    }
}

void ProgramText::Go(const Motion& motion) {
    const double radius = motion.turn == 0.0 ? 0.0 : std::hypot(motion.from.x - motion.center.u, motion.from.y - motion.center.v);
    if (radius * std::abs(motion.turn) > 0.02 && radius > 0.01) {
        // An arc whose rounded ends meet would become a whole turn, or none. Half a turn has its ends far apart.
        const int count = std::abs(motion.turn) > 0.9 * std::numbers::pi ? 2 + static_cast<int>(std::abs(motion.turn) / std::numbers::pi / 1.01) : 1;
        for (int i = 0; i < count; ++i) {
            Arc(motion, static_cast<double>(i) / count, static_cast<double>(i + 1) / count);
        }
        return;
    }
    std::string line;
    Put('X', motion.to.x, x_, line);
    Put('Y', motion.to.y, y_, line);
    Put('Z', motion.to.z, z_, line);
    if (line.empty()) {
        return;
    }
    Way(motion.rapid ? 0 : 1, line);
    if (!motion.rapid) {
        Put('F', std::max(std::round(motion.feed), 1.0), feed_, line);
    }
    Line(line);
}

void ProgramText::Arc(const Motion& motion, double start, double end) {
    const auto from = motion.At(start);
    const auto to = motion.At(end);
    std::string line;
    x_.reset(); // An arc names its end, whatever it is
    y_.reset();
    Put('X', to.x, x_, line);
    Put('Y', to.y, y_, line);
    Put('Z', to.z, z_, line);
    line += " I" + NumberText(motion.center.u - Rounded(from.x), kDecimals);
    line += " J" + NumberText(motion.center.v - Rounded(from.y), kDecimals);
    Way(motion.turn > 0.0 ? 3 : 2, line);
    Put('F', std::max(std::round(motion.feed), 1.0), feed_, line);
    Line(line);
}

} // namespace spark3d::machining
