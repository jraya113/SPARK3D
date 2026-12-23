#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::simulation {

/// Where a printed part gets more infill than elsewhere.
///
/// The regions lie on a grid of places, each with a level. Level 0 is the infill of the part, and
/// each higher one is denser. The regions are nested, as slicers need them: around level 2, there
/// is always some of level 1.
struct InfillPlan {
    kernel::Vec3 origin;
    double step = 0.0; // mm, between two places of the grid
    std::array<int, 3> count{};
    std::vector<double> densities;    // Of level 1 and above, from 0 to 1
    std::vector<std::uint8_t> levels; // X runs fastest. The outermost places have level 0

    [[nodiscard]] bool IsEmpty() const noexcept { return levels.empty(); }
    /// `base` where nothing was added.
    [[nodiscard]] double DensityAt(const kernel::Vec3& at, double base) const;
    friend bool operator==(const InfillPlan& a, const InfillPlan& b);
};

/// A closed surface that turns outward.
struct ClosedSurface {
    std::vector<kernel::Vec3> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};
/// Around everything of this level and above. DensityAt has the same borders.
[[nodiscard]] ClosedSurface SurfaceOf(const InfillPlan& plan, std::size_t level);

/// How the infill in one element is loaded.
struct InfillLoad {
    kernel::Vec3 at;
    double reach = 0.0;   // mm, from the middle of the element to its corners
    double density = 1.0;
    double volume = 0.0;  // mm3
    double energy = 0.0;  // N mm in each mm3 of plastic, which the load stores by bending the infill
};

/// A plan without denser regions for a body in this box.
[[nodiscard]] InfillPlan EmptyPlan(const kernel::BoundingBox& body, double base, double most);
/// Spreads the infill anew, so that it stiffens the part most for its weight. That is the case when
/// all of the plastic stores the same energy, so places that store more get denser. `mean` is the
/// density of the whole infill afterwards, and `base` the lowest one.
void Reinforce(InfillPlan& plan, const std::vector<InfillLoad>& loads, double base, double mean);

/// The levels as text, for the document, and back. False when the text does not fit the plan.
[[nodiscard]] std::string LevelsToText(const InfillPlan& plan);
[[nodiscard]] bool LevelsFromText(InfillPlan& plan, const std::string& text);

} // namespace spark3d::simulation
