#include "spark3d/generators/hole_sizes.hpp"

#include "spark3d/generators/bolts.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::generators {

namespace {

constexpr double kInch = 25.4;
constexpr double kSame = 1.0e-3;

struct FitRow {
    double screw;
    std::array<double, 3> holes; // Close, normal, loose
};

// ISO 273
constexpr std::array kMetricFits{
    FitRow{1.0, {1.1, 1.2, 1.3}},    FitRow{1.6, {1.7, 1.8, 2.0}},    FitRow{2.0, {2.2, 2.4, 2.6}},    FitRow{2.5, {2.7, 2.9, 3.1}},
    FitRow{3.0, {3.2, 3.4, 3.6}},    FitRow{4.0, {4.3, 4.5, 4.8}},    FitRow{5.0, {5.3, 5.5, 5.8}},    FitRow{6.0, {6.4, 6.6, 7.0}},
    FitRow{8.0, {8.4, 9.0, 10.0}},   FitRow{10.0, {10.5, 11.0, 12.0}}, FitRow{12.0, {13.0, 13.5, 14.5}}, FitRow{14.0, {15.0, 15.5, 16.5}},
    FitRow{16.0, {17.0, 17.5, 18.5}}, FitRow{18.0, {19.0, 20.0, 21.0}}, FitRow{20.0, {21.0, 22.0, 24.0}}, FitRow{22.0, {23.0, 24.0, 26.0}},
    FitRow{24.0, {25.0, 26.0, 28.0}}, FitRow{27.0, {28.0, 30.0, 32.0}}, FitRow{30.0, {31.0, 33.0, 35.0}}};

// ASME B18.2.8, in 1/64 inch
constexpr std::array kInchFits{
    FitRow{0.25, {17, 18, 19}},   FitRow{0.3125, {21, 22, 23}}, FitRow{0.375, {25, 26, 27}},
    FitRow{0.4375, {29, 30, 31}}, FitRow{0.5, {34, 36, 39}},    FitRow{0.625, {42, 44, 47}},
    FitRow{0.75, {50, 52, 58}},   FitRow{0.875, {58, 60, 66}},  FitRow{1.0, {66, 70, 74}}};

struct BoreRow {
    double screw;
    double bore;
};
// DIN 974-1, row 1
constexpr std::array kMetricBores{BoreRow{3, 6.5}, BoreRow{4, 8},   BoreRow{5, 10},  BoreRow{6, 11},  BoreRow{8, 15},
                                  BoreRow{10, 18}, BoreRow{12, 20}, BoreRow{14, 24}, BoreRow{16, 26}, BoreRow{18, 30},
                                  BoreRow{20, 33}, BoreRow{22, 36}, BoreRow{24, 40}, BoreRow{27, 43}, BoreRow{30, 50}};
// ASME B18.3, in 1/32 inch
constexpr std::array kInchBores{BoreRow{0.25, 14}, BoreRow{0.3125, 17}, BoreRow{0.375, 20}, BoreRow{0.4375, 23}, BoreRow{0.5, 26},
                                BoreRow{0.625, 32}, BoreRow{0.75, 38},   BoreRow{0.875, 44}, BoreRow{1.0, 52}};

template <typename Rows>
auto RowOf(const Rows& rows, double screw) {
    return std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return std::abs(row.screw - screw) < kSame; });
}

/// How far a socket head lies below the face, DIN 974-1.
double Below(double screw) {
    return screw <= 1.4 ? 0.2 : screw <= 6.0 ? 0.4 : screw <= 20.0 ? 0.6 : screw <= 27.0 ? 0.8 : 1.0;
}

std::vector<TaperThread> NptThreads() {
    struct Row {
        const char* size;
        double outside; // Of the pipe, inches
        double turns;   // Per inch
        double hand;    // How far the pipe goes in by hand
    };
    constexpr std::array kRows{Row{"1/16", 0.3125, 27, 0.160}, Row{"1/8", 0.405, 27, 0.1615}, Row{"1/4", 0.540, 18, 0.2278},
                               Row{"3/8", 0.675, 18, 0.240},   Row{"1/2", 0.840, 14, 0.320},  Row{"3/4", 1.050, 14, 0.339},
                               Row{"1", 1.315, 11.5, 0.400},   Row{"1-1/4", 1.660, 11.5, 0.420}, Row{"1-1/2", 1.900, 11.5, 0.420},
                               Row{"2", 2.375, 11.5, 0.436}};
    std::vector<TaperThread> out;
    for (const auto& row : kRows) {
        const double pitch = 1.0 / row.turns;
        // The pitch diameter at the end of the pipe, and then at the face of the hole
        const double end = row.outside - (0.05 * row.outside + 1.1) * pitch;
        const double atFace = end + row.hand / 16.0;
        const std::string turns = row.turns == 11.5 ? "11.5" : std::to_string(static_cast<int>(row.turns));
        out.push_back({std::string(row.size) + "-" + turns + " NPT", pitch * kInch, (atFace - 0.8 * pitch) * kInch,
                       (row.hand + 3.0 * pitch) * kInch});
    }
    return out;
}

std::vector<TaperThread> Iso7Threads() {
    struct Row {
        const char* size;
        double outside; // Of the thread at the face
        double turns;   // Per inch
        double length;  // Of the useful thread
    };
    constexpr std::array kRows{Row{"1/16", 7.723, 28, 6.5},   Row{"1/8", 9.728, 28, 6.5},    Row{"1/4", 13.157, 19, 9.7},
                               Row{"3/8", 16.662, 19, 10.1},  Row{"1/2", 20.955, 14, 13.2},  Row{"3/4", 26.441, 14, 14.5},
                               Row{"1", 33.249, 11, 16.8},    Row{"1 1/4", 41.910, 11, 19.1}, Row{"1 1/2", 47.803, 11, 19.1},
                               Row{"2", 59.614, 11, 23.4}};
    std::vector<TaperThread> out;
    for (const auto& row : kRows) {
        const double pitch = kInch / row.turns;
        out.push_back({std::string("Rc ") + row.size, pitch, row.outside - 1.280654 * pitch, row.length});
    }
    return out;
}

} // namespace

double ClearanceHole(double screwDiameter, HoleFit fit) {
    const auto at = static_cast<std::size_t>(fit);
    if (const auto row = RowOf(kMetricFits, screwDiameter); row != kMetricFits.end()) {
        return row->holes.at(at);
    }
    const auto row = RowOf(kInchFits, screwDiameter / kInch);
    return row == kInchFits.end() ? 0.0 : row->holes.at(at) * kInch / 64.0;
}

const std::vector<ScrewSize>& ScrewSizes(bool inch) {
    static const std::vector<ScrewSize> kMetric = [] {
        std::vector<ScrewSize> out;
        for (const auto& row : kMetricFits) {
            const int tenths = static_cast<int>(std::lround(row.screw * 10.0));
            out.push_back({"M" + std::to_string(tenths / 10) + (tenths % 10 ? "." + std::to_string(tenths % 10) : ""), row.screw});
        }
        return out;
    }();
    static const std::vector<ScrewSize> kInches = [] {
        constexpr std::array kNames{"1/4", "5/16", "3/8", "7/16", "1/2", "5/8", "3/4", "7/8", "1"};
        static_assert(kNames.size() == kInchFits.size());
        std::vector<ScrewSize> out;
        for (std::size_t i = 0; i < kNames.size(); ++i) {
            out.push_back({kNames.at(i), kInchFits.at(i).screw * kInch});
        }
        return out;
    }();
    return inch ? kInches : kMetric;
}

HeadSeat SeatFor(double screwDiameter, HoleFastener fastener) {
    const BoltSize* size = FindBoltSize(screwDiameter);
    if (!size) {
        return {};
    }
    switch (fastener) {
    case HoleFastener::Hex:
        return {std::ceil(1.1 * size->washerOuter), std::ceil(size->hexHeight + size->washerThickness), 0.0};
    case HoleFastener::Countersunk:
        return size->sinkKey > 0.0 ? HeadSeat{size->sinkDiameter, 0.0, size->sinkAngle} : HeadSeat{};
    case HoleFastener::Socket: break;
    }
    if (size->inch) {
        const auto row = RowOf(kInchBores, screwDiameter / kInch);
        return row == kInchBores.end() ? HeadSeat{} : HeadSeat{row->bore * kInch / 32.0, screwDiameter, 0.0};
    }
    const auto row = RowOf(kMetricBores, screwDiameter);
    return row == kMetricBores.end() ? HeadSeat{} : HeadSeat{row->bore, screwDiameter + Below(screwDiameter), 0.0};
}

const std::vector<TaperThread>& TaperThreads(TaperStandard standard) {
    static const std::vector<TaperThread> kNpt = NptThreads();
    static const std::vector<TaperThread> kIso = Iso7Threads();
    return standard == TaperStandard::Npt ? kNpt : kIso;
}

const TaperThread* FindTaperThread(double diameter, double pitch, TaperStandard* standard) {
    for (const auto each : {TaperStandard::Npt, TaperStandard::Iso7}) {
        for (const auto& thread : TaperThreads(each)) {
            if (std::abs(thread.diameter - diameter) < 1.0e-6 && std::abs(thread.pitch - pitch) < 1.0e-6) {
                if (standard) {
                    *standard = each;
                }
                return &thread;
            }
        }
    }
    return nullptr;
}

const std::vector<std::string>& ThreadClasses(bool unified, bool isHole) {
    static const std::vector<std::string> kMetricHole{"6H", "5H", "7H", "6G"};
    static const std::vector<std::string> kMetricShaft{"6g", "4g6g", "6h", "8g"};
    static const std::vector<std::string> kInchHole{"2B", "1B", "3B"};
    static const std::vector<std::string> kInchShaft{"2A", "1A", "3A"};
    return unified ? (isHole ? kInchHole : kInchShaft) : (isHole ? kMetricHole : kMetricShaft);
}

} // namespace spark3d::generators
