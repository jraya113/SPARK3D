#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::assembly {

struct CheckedPart {
    std::string id;
    kernel::Shape shape; // Where it is in the model
};

enum class PairState {
    Overlap,
    TooClose, // Closer than the check asks for, without touching
    Touch,
    NotChecked, // `note` says why
};

/// Two parts that are not simply apart.
struct PairCheck {
    std::string a;
    std::string b;
    PairState state = PairState::Touch;
    double distance = 0.0;
    double volume = 0.0;   // Of the overlap. 0 when only the surfaces are known, as with meshes
    kernel::Shape overlap{};// Null when `volume` is 0
    kernel::Vec3 atA{};     // Where they are nearest to each other, or where they meet
    kernel::Vec3 atB{};
    std::string note{};
};

struct ClearanceOptions {
    double least = 0.0;       // Pairs closer than this are too close. 0 finds overlaps only
    bool withTouching = false; // Lists parts that only touch as well
    std::set<std::pair<std::string, std::string>> ignored{}; // The smaller ID first
};

struct ClearanceReport {
    std::vector<PairCheck> pairs; // Overlaps first, the largest one first. Then the closest ones
    int checked = 0;              // Pairs that were near enough to look at
    bool wasStopped = false;
};

/// Checks every part against every other one. `goesOn` is asked with the share that is done, from 0 to 1,
/// and stops the check with false.
[[nodiscard]] ClearanceReport CheckClearances(const std::vector<CheckedPart>& parts, const ClearanceOptions& options,
                                              const std::function<bool(double)>& goesOn = {});

/// The key of a pair in ClearanceOptions::ignored.
[[nodiscard]] std::pair<std::string, std::string> PairKey(const std::string& a, const std::string& b);

} // namespace spark3d::assembly
