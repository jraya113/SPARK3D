#include "spark3d/mbd/tolerances.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <limits>

namespace spark3d::mbd {

namespace {

// --- ISO 286, in thousandths of a millimetre ---

/// Upper ends of the ranges of sizes. A range contains its upper end, but not its lower one.
constexpr std::array<double, 13> kSizes{3, 6, 10, 18, 30, 50, 80, 120, 180, 250, 315, 400, 500};

using Row = std::array<int, 13>;
constexpr int kFirstGrade = 4; // Only needed to work out the holes of grade 5
constexpr std::array<Row, 10> kGrades{{
    {3, 4, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20},
    {4, 5, 6, 8, 9, 11, 13, 15, 18, 20, 23, 25, 27},
    {6, 8, 9, 11, 13, 16, 19, 22, 25, 29, 32, 36, 40},
    {10, 12, 15, 18, 21, 25, 30, 35, 40, 46, 52, 57, 63},
    {14, 18, 22, 27, 33, 39, 46, 54, 63, 72, 81, 89, 97},
    {25, 30, 36, 43, 52, 62, 74, 87, 100, 115, 130, 140, 155},
    {40, 48, 58, 70, 84, 100, 120, 140, 160, 185, 210, 230, 250},
    {60, 75, 90, 110, 130, 160, 190, 220, 250, 290, 320, 360, 400},
    {100, 120, 150, 180, 210, 250, 300, 350, 400, 460, 520, 570, 630},
    {140, 180, 220, 270, 330, 390, 460, 540, 630, 720, 810, 890, 970},
}};

/// Distance of the shaft's tolerance zone from the exact size. Below it for c to g, above it for k to p.
constexpr Row kD{20, 30, 40, 50, 65, 80, 100, 120, 145, 170, 190, 210, 230};
constexpr Row kE{14, 20, 25, 32, 40, 50, 60, 72, 85, 100, 110, 125, 135};
constexpr Row kF{6, 10, 13, 16, 20, 25, 30, 36, 43, 50, 56, 62, 68};
constexpr Row kG{2, 4, 5, 6, 7, 9, 10, 12, 14, 15, 17, 18, 20};
constexpr Row kK{0, 1, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4, 5};
constexpr Row kM{2, 4, 6, 7, 8, 9, 11, 13, 15, 17, 20, 21, 23};
constexpr Row kN{4, 8, 10, 12, 15, 17, 20, 23, 27, 31, 34, 37, 40};
constexpr Row kP{6, 12, 15, 18, 22, 26, 32, 37, 43, 50, 56, 62, 68};

/// These letters have smaller steps.
constexpr std::array<double, 23> kFineSizes{3, 6, 10, 18, 30, 40, 50, 65, 80, 100, 120, 140,
                                            160, 180, 200, 225, 250, 280, 315, 355, 400, 450, 500};
using FineRow = std::array<int, 23>;
constexpr FineRow kC{60, 70, 80, 95, 110, 120, 130, 140, 150, 170, 180, 200,
                     210, 230, 240, 260, 280, 300, 330, 360, 400, 440, 480};
constexpr FineRow kR{10, 15, 19, 23, 28, 34, 34, 41, 43, 51, 54, 63,
                     65, 68, 77, 80, 84, 94, 98, 108, 114, 126, 132};
constexpr FineRow kS{14, 19, 23, 28, 35, 43, 43, 53, 59, 71, 79, 92,
                     100, 108, 122, 130, 140, 158, 170, 190, 208, 232, 252};

template <typename Table>
std::size_t RangeOf(const Table& ends, double size) {
    return static_cast<std::size_t>(std::lower_bound(ends.begin(), ends.end(), size - 1.0e-9) - ends.begin());
}

/// Nothing for a letter that is not in the tables.
std::optional<int> Deviation(char letter, double size) {
    const auto coarse = RangeOf(kSizes, size);
    const auto fine = RangeOf(kFineSizes, size);
    switch (letter) {
    case 'c': return kC[fine];
    case 'd': return kD[coarse];
    case 'e': return kE[coarse];
    case 'f': return kF[coarse];
    case 'g': return kG[coarse];
    case 'h': return 0;
    case 'k': return kK[coarse];
    case 'm': return kM[coarse];
    case 'n': return kN[coarse];
    case 'p': return kP[coarse];
    case 'r': return kR[fine];
    case 's': return kS[fine];
    default: return std::nullopt;
    }
}

// --- General tolerances ---

constexpr double kNone = 0.0;
constexpr std::array<double, 8> kLengthEnds{3, 6, 30, 120, 400, 1000, 2000, 4000};
constexpr std::array<std::array<double, 8>, 4> kLengths{{
    {0.05, 0.05, 0.1, 0.15, 0.2, 0.3, 0.5, kNone},
    {0.1, 0.1, 0.2, 0.3, 0.5, 0.8, 1.2, 2.0},
    {0.2, 0.3, 0.5, 0.8, 1.2, 2.0, 3.0, 4.0},
    {kNone, 0.5, 1.0, 1.5, 2.5, 4.0, 6.0, 8.0},
}};
constexpr double kAnyLength = std::numeric_limits<double>::max();
constexpr std::array<double, 5> kLegEnds{10, 50, 120, 400, kAnyLength};
constexpr std::array<std::array<double, 5>, 4> kMinutes{{
    {60, 30, 20, 10, 5},
    {60, 30, 20, 10, 5},
    {90, 60, 30, 15, 10},
    {180, 120, 60, 30, 20},
}};
constexpr std::array<double, 11> kWeldedEnds{30, 120, 400, 1000, 2000, 4000, 8000, 12000, 16000, 20000, kAnyLength};
constexpr std::array<std::array<double, 11>, 4> kWelded{{
    {1, 1, 1, 2, 3, 4, 5, 6, 7, 8, 9},
    {1, 2, 2, 3, 4, 6, 8, 10, 12, 14, 16},
    {1, 3, 4, 6, 8, 11, 14, 18, 21, 24, 27},
    {1, 4, 7, 9, 12, 16, 21, 27, 32, 36, 40},
}};
constexpr std::array<double, 3> kWeldedLegEnds{400, 1000, kAnyLength};
constexpr std::array<std::array<double, 3>, 4> kWeldedMinutes{{
    {20, 15, 10},
    {45, 30, 20},
    {60, 45, 30},
    {90, 75, 60},
}};

bool IsClass(GeneralTolerance value) { return value != GeneralTolerance::None && value != GeneralTolerance::ByDecimals; }
bool IsWelded(GeneralTolerance value) { return value >= GeneralTolerance::WeldedA && value <= GeneralTolerance::WeldedD; }
std::size_t ClassOf(GeneralTolerance value) {
    return static_cast<std::size_t>(value) - static_cast<std::size_t>(IsWelded(value) ? GeneralTolerance::WeldedA : GeneralTolerance::Fine);
}

} // namespace

kernel::Result<Limits> FitLimits(std::string_view fit, double size) {
    using Out = kernel::Result<Limits>;
    const std::string name(fit);
    if (!(size > 0.0) || size > kSizes.back()) {
        return Out::Failure("Fits are only known for sizes up to 500 mm");
    }
    std::size_t letters = 0;
    while (letters < fit.size() && std::isalpha(static_cast<unsigned char>(fit[letters])) != 0) {
        ++letters;
    }
    const std::string_view digits = fit.substr(letters);
    if (letters == 0 || digits.empty() || digits.size() > 2 ||
        !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return Out::Failure("'" + name + "' is no fit. Write it like H7 or g6");
    }
    int grade = 0;
    for (const char c : digits) {
        grade = 10 * grade + (c - '0');
    }
    constexpr int kLastGrade = kFirstGrade + static_cast<int>(kGrades.size()) - 1;
    if (grade <= kFirstGrade || grade > kLastGrade) {
        return Out::Failure("The grade of a fit goes from 5 to 13");
    }
    const auto range = RangeOf(kSizes, size);
    const auto width = [&](int g) { return kGrades[static_cast<std::size_t>(g - kFirstGrade)][range]; };
    const double zone = width(grade);
    const auto limits = [](double upper, double lower) { return Out::Success({upper / 1000.0, lower / 1000.0}); };

    const std::string_view letter = fit.substr(0, letters);
    if (letter == "js" || letter == "JS") {
        return limits(0.5 * zone, -0.5 * zone);
    }
    const bool isHole = std::isupper(static_cast<unsigned char>(letter[0])) != 0;
    const char low = static_cast<char>(std::tolower(static_cast<unsigned char>(letter[0])));
    const auto known = letters == 1 ? Deviation(low, size) : std::nullopt;
    if (!known) {
        return Out::Failure("The fit '" + name + "' is not in the table. Type its two limits instead");
    }
    double deviation = *known;
    if (low <= 'h') { // The shaft is smaller than its size, the hole is larger.
        return isHole ? limits(deviation + zone, deviation) : limits(-deviation, -deviation - zone);
    }
    if (!isHole) {
        if (low == 'k' && grade > 7) {
            deviation = 0.0;
        }
        return limits(deviation + zone, deviation);
    }
    const bool isTiny = size <= kSizes.front();
    if (low == 'k' && grade > 8 && !isTiny) {
        return Out::Failure("There is no hole K" + std::to_string(grade) + " above 3 mm");
    }
    // With the shaft of the next finer grade, a hole fits as tightly as the same pair does the other
    // way round. That moves the zone of the finer grades.
    const bool moves = !isTiny && grade <= (low <= 'n' ? 8 : 7);
    double upper = -deviation + (moves ? zone - width(grade - 1) : 0.0);
    if (low == 'n' && grade > 8 && !isTiny) {
        upper = 0.0;
    }
    if (low == 'm' && grade == 6 && size > 250.0 && size <= 315.0) {
        upper = -9.0; // The one exception in the standard
    }
    return limits(upper, upper - zone);
}

const char* GeneralToleranceKey(GeneralTolerance value) {
    constexpr std::array kKeys{"none", "fine", "medium", "coarse", "veryCoarse", "weldedA", "weldedB", "weldedC", "weldedD", "decimals"};
    return kKeys[static_cast<std::size_t>(value)];
}

const char* GeneralToleranceText(GeneralTolerance value) {
    constexpr std::array kTexts{"", "ISO 2768-f", "ISO 2768-m", "ISO 2768-c", "ISO 2768-v",
                                "ISO 13920-A", "ISO 13920-B", "ISO 13920-C", "ISO 13920-D", ""};
    return kTexts[static_cast<std::size_t>(value)];
}

std::optional<double> GeneralLength(GeneralTolerance value, double length) {
    if (!IsClass(value) || !(length > 0.0)) {
        return std::nullopt;
    }
    if (IsWelded(value)) {
        return length < 2.0 ? std::nullopt : std::optional(kWelded[ClassOf(value)][RangeOf(kWeldedEnds, length)]);
    }
    const auto range = RangeOf(kLengthEnds, length);
    if (length < 0.5 || range == kLengthEnds.size() || kLengths[ClassOf(value)][range] == kNone) {
        return std::nullopt;
    }
    return kLengths[ClassOf(value)][range];
}

std::optional<double> GeneralAngle(GeneralTolerance value, double leg) {
    if (!IsClass(value) || !(leg > 0.0)) {
        return std::nullopt;
    }
    const auto row = ClassOf(value);
    return (IsWelded(value) ? kWeldedMinutes[row][RangeOf(kWeldedLegEnds, leg)] : kMinutes[row][RangeOf(kLegEnds, leg)]) / 60.0;
}

} // namespace spark3d::mbd
