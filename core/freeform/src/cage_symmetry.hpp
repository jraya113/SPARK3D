#pragma once

#include "spark3d/freeform/cage_edit.hpp"
#include "subdivision.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::freeform {

[[nodiscard]] std::set<int> PointsOf(const Cage& cage, const CageSelection& selection);

/// The matching parts of a cage on the other side of a plane.
class Mirror {
public:
    Mirror(const Cage& cage, const kernel::Plane3& plane);

    [[nodiscard]] kernel::Vec3 operator()(const kernel::Vec3& p) const {
        return Plus(p, normal_, -2.0 * HeightOf(p));
    }
    /// How far a place lies in front of the plane, or behind it.
    [[nodiscard]] double HeightOf(const kernel::Vec3& p) const { return Dot(Minus(p, origin_), normal_); }
    /// Places that are closer than this count as the same.
    [[nodiscard]] double Reach() const { return reach_; }

    /// -1 when there is none.
    [[nodiscard]] int PointAcross(int point) const;
    /// Nothing when the cage has no part that matches.
    [[nodiscard]] std::optional<CageSelection> Across(const CageSelection& selection) const;

private:
    const Cage& cage_;
    kernel::Vec3 origin_;
    kernel::Vec3 normal_;
    double reach_ = 0.0;
};

/// New places of points, by index.
using Moves = std::map<int, kernel::Vec3>;

/// Adds the moves of the points across the mirror. A point that is moved from both sides ends halfway,
/// so one in the plane stays there. Without a mirror, the moves stay as they are.
[[nodiscard]] Moves OnBothSides(Moves moves, const Mirror* mirror);

/// Turns the lasting symmetry on, off or to another plane. A form that is not alike yet gets a copy of
/// one side in the place of the other.
[[nodiscard]] kernel::Result<Cage> SetSymmetry(const Cage& cage, const CageEdit& edit);

/// The points that give the surface of the selected parts its shape, with those that are frozen already.
[[nodiscard]] std::vector<int> Frozen(const Cage& cage, const CageSelection& selection, const CageSelection& across);
/// The frozen points without those of the selected parts.
[[nodiscard]] std::vector<int> Unfrozen(const Cage& cage, const CageSelection& selection, const CageSelection& across);

/// What is frozen and alike in a cage has to be so after a change too. Writes it into `after`, or says
/// why the change is not possible.
[[nodiscard]] std::string CarryOver(const Cage& before, Cage& after);

/// Four faces in the place of each one.
[[nodiscard]] Cage RefineAll(const Cage& cage);

} // namespace spark3d::freeform
