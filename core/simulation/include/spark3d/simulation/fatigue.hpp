#pragma once

#include "spark3d/simulation/fatigue_settings.hpp"
#include "spark3d/simulation/study.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

// How often a load can come and go before a crack starts. The stress comes from a stress study, so
// it already has the peaks at notches, and the curves are those of smooth samples.
namespace spark3d::simulation {

struct StudyResult;

/// One group of equal swings, as multiples of the loads of the study.
struct LoadSwing {
    double range = 0.0; // From the lowest to the highest value
    double mean = 0.0;  // Halfway between them
    double count = 0.0; // 0.5 for a swing that does not come back

    friend bool operator==(const LoadSwing&, const LoadSwing&) = default;
};

/// Counts the swings of a load history with the rainflow method of ASTM E1049. Equal ones are joined, the
/// smallest range comes first.
[[nodiscard]] std::vector<LoadSwing> CountRainflow(const std::vector<double>& history);
/// The swings of one cycle, or of one run through the history. That one starts and ends at its highest
/// value, because it comes again and again.
[[nodiscard]] std::vector<LoadSwing> SwingsOf(const FatigueSettings& settings);

/// Numbers with commas, semicolons, spaces or new lines between them, as in a text file. Fails with a reason.
[[nodiscard]] kernel::Result<std::vector<double>> ReadHistory(std::string_view text);

/// How often a stress that goes back and forth can come before a crack starts.
struct EnduranceCurve {
    /// Cycles and the stress in MPa to each side of zero. The cycles grow and the stress falls. Straight
    /// lines join them in a plot with logarithmic scales, and the outer ones go on beyond the points.
    std::vector<std::array<double, 2>> points;
    double limit = 0.0;    // MPa. Below it, the part lasts for ever. 0 when there is no such stress
    double strongest = 0.0; // MPa. The part breaks at the first pull that reaches it
    bool welded = false;   // The whole range counts, no matter where its middle is
    bool estimated = true; // From the strength, not from fatigue tests of the material

    /// Endless when it lasts for ever.
    [[nodiscard]] double CyclesAt(double amplitude) const;
};

/// Fails with a reason when neither fatigue tests nor the tensile strength are known.
[[nodiscard]] kernel::Result<EnduranceCurve> CurveOf(const Material& material, const FatigueSettings& settings);

/// The stress back and forth that does as much harm as `amplitude` around `mean`. A push does not count as help.
/// Endless when the steady part alone breaks the material.
[[nodiscard]] double WithoutMean(double amplitude, double mean, const Material& material, MeanCorrection correction);

/// How often the cycle or the history can come when the loads of the study cause this stress, by the rule of Miner.
/// A push is negative.
[[nodiscard]] double LifeAt(double stress, const std::vector<LoadSwing>& swings, const EnduranceCurve& curve, const Material& material, MeanCorrection correction);

/// Lives above this one count as endless.
inline constexpr double kEndlessCycles = 1.0e12;

/// The place at a weld where a crack starts first.
struct WeldLife {
    std::string bodyId;    // Of the weld
    std::string partId;    // Where the crack starts beside the weld. Empty when it starts at the root
    kernel::Vec3 at;
    double stress = 0.0;   // MPa, at the full load: beside the weld without the peak of its corner, or in the throat
    double cycles = 0.0;
    double reserve = 0.0;  // By how much the loads can grow
    bool isAtRoot = false; // The crack grows from inside through the weld
    bool isKnown = false;  // False when the shape of the weld or of the parts gives no place to look at
};

struct FatigueResult {
    std::vector<double> cycles;  // For each node, at most kEndlessCycles
    std::vector<double> reserve; // For each node: by how much the loads can grow so that it still lasts for the wanted cycles
    double shortest = 0.0;       // Cycles
    double lowestReserve = 0.0;
    int node = -1;               // Where a crack starts first
    double stress = 0.0;         // MPa there, at the full load. Negative for a push
    std::size_t part = 0;        // Where that is, in the order of BodiesOf
    int weld = -1;               // In `welds`, when a crack starts there first
    std::vector<WeldLife> welds; // Of the bodies that are welds
    bool estimated = true;
};

/// Finds the life at every node from the first step of a solved study. Fails with a reason.
[[nodiscard]] kernel::Result<FatigueResult> FindFatigue(const StudyResult& result);

/// The study whose stress a fatigue study needs.
[[nodiscard]] Study StressStudyOf(const Study& fatigue);

/// "350 000 cycles", "3.2 million cycles" or "practically for ever".
[[nodiscard]] std::string CyclesText(double cycles);

} // namespace spark3d::simulation
