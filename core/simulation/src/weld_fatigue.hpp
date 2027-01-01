#pragma once

#include "spark3d/simulation/run_study.hpp"

#include <functional>
#include <vector>

namespace spark3d::simulation {

/// A place at the end of a weld where cracks start, on the surface of a part.
struct CrackPlace {
    kernel::Vec3 at;
    kernel::Vec3 away;   // On the part, away from the weld
    kernel::Vec3 normal; // Of the part, outward
    double thickness = 0.0;
    double reach = 0.0; // Up to here, the sharp corners of the weld change the stress
};

/// Along both sides of the weld, and at the ends of each run that does not close.
[[nodiscard]] std::vector<CrackPlace> CrackPlacesOf(const WeldedJoint& weld);

/// The size of the elements that the stress beside welds needs, by the place. `usual` is what the parts have elsewhere.
[[nodiscard]] std::function<double(const kernel::Vec3&)> SizeAtWelds(const std::vector<WeldedJoint>& welds, double usual);

/// Finds how long each weld lasts, and puts that into result.fatigue in place of the stress beside and in the weld, which
/// grows without end when the elements get smaller. Uses the stress across the edge of the weld at 0.4 and 1.0 times the
/// thickness from it, after the recommendations of the International Institute of Welding, and the force in its throat.
void AddWeldLives(StudyResult& result, const std::vector<WeldedJoint>& welds);

} // namespace spark3d::simulation
