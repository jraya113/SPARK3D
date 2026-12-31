#pragma once

#include <vector>

namespace spark3d::simulation {

/// How the loads of a fatigue study come and go. All of them change together.
enum class LoadCycle {
    OnAndOff,     // From nothing to the full load and back
    BackAndForth, // From the full load to the same one the other way around
    Ratio,        // From the full load to `ratio` times that load
    History,      // Through the values of `history`, again and again
};

/// How a steady pull shortens the life, on top of the part of the stress that comes and goes.
enum class MeanCorrection {
    Goodman,   // A straight line to the tensile strength. Usual, and on the safe side
    Gerber,    // A parabola to the tensile strength. Fits tests of tough metals best
    Soderberg, // A straight line to the yield strength. The most careful one
    None,
};

/// Cracks start at the surface, so its finish counts.
enum class SurfaceFinish { Polished, Ground, Machined, Rolled, Forged, Welded };

struct FatigueSettings {
    LoadCycle cycle = LoadCycle::OnAndOff;
    double ratio = 0.0;          // From -1 to less than 1
    std::vector<double> history; // Multiples of the loads of the study, in the order in which they come
    MeanCorrection mean = MeanCorrection::Goodman;
    SurfaceFinish finish = SurfaceFinish::Machined;
    double wantedCycles = 1.0e6; // Or runs through the history
    double survive = 0.99;       // The share of parts that has to last that long. One of SurvivalShares()

    friend bool operator==(const FatigueSettings&, const FatigueSettings&) = default;
};

/// The shares for which a factor is known, the lowest first.
[[nodiscard]] const std::vector<double>& SurvivalShares();
/// Names for the user.
[[nodiscard]] const char* TitleOf(LoadCycle cycle);
[[nodiscard]] const char* TitleOf(MeanCorrection mean);
[[nodiscard]] const char* TitleOf(SurfaceFinish finish);

} // namespace spark3d::simulation
