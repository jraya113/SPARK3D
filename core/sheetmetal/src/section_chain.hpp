#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <gp_Pnt2d.hxx>
#include <gp_Vec2d.hxx>

#include <cmath>
#include <vector>

namespace spark3d::sheetmetal {

/// One piece of a section, with a direction. An arc turns left when `turn` is positive.
struct Piece {
    gp_Pnt2d from;
    gp_Pnt2d to;
    gp_Pnt2d center;
    double turn = 0.0; // Radians. 0 is a line

    [[nodiscard]] bool IsLine() const { return turn == 0.0; }
    [[nodiscard]] double Radius() const { return center.Distance(from); }
    [[nodiscard]] double Length() const { return IsLine() ? from.Distance(to) : Radius() * std::abs(turn); }
    [[nodiscard]] gp_Vec2d Direction(bool atEnd) const {
        if (IsLine()) {
            return gp_Vec2d(from, to).Normalized();
        }
        const gp_Vec2d arm = gp_Vec2d(center, atEnd ? to : from).Normalized();
        return turn > 0.0 ? gp_Vec2d(-arm.Y(), arm.X()) : gp_Vec2d(arm.Y(), -arm.X());
    }
    [[nodiscard]] Piece Reversed() const { return {to, from, center, -turn}; }
    /// The same piece, `distance` mm to the left.
    [[nodiscard]] Piece Moved(double distance) const {
        const auto left = [&](const gp_Pnt2d& p, bool atEnd) {
            const gp_Vec2d d = Direction(atEnd);
            return p.Translated(gp_Vec2d(-d.Y(), d.X()) * distance);
        };
        return {left(from, false), left(to, true), center, turn};
    }
};

/// The curves in one row, end to end, as the first of them was drawn. A closed section may also be one
/// circle.
[[nodiscard]] kernel::Result<std::vector<Piece>> Chain(const std::vector<kernel::ProfileCurve>& curves, bool closed);

} // namespace spark3d::sheetmetal
