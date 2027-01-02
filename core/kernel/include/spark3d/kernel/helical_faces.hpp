#pragma once

#include <TopoDS_Face.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

// The sides of threads, and of other grooves and ridges that wind around an axis.
namespace spark3d::kernel {

inline constexpr double kTurn = 2.0 * std::numbers::pi;
inline constexpr double kHelixOff = 2.0e-3; // How far a helical face in a file may be off, in mm

/// One side of a groove or ridge, with the indices of its faces. At the radius r and the angle t it is at the height level + slope * r + rise * t.
struct Flank {
    std::vector<int> faces;
    double rise = 0.0;
    double level = 0.0, slope = 0.0;
    double near = 0.0, far = 0.0;   // Radii
    double first = 0.0, last = 0.0; // Angles
    bool looksUp = false;

    [[nodiscard]] double At(double radius) const { return level + slope * radius; }
    /// Counts the angles from another turn.
    void Shift(double turns) {
        first += turns * kTurn;
        last += turns * kTurn;
        level -= turns * kTurn * rise;
    }
};

/// Measures around an axis.
struct Frame {
    explicit Frame(const gp_Ax1& axis) : axes(axis.Location(), axis.Direction()) {}
    gp_Ax2 axes;

    [[nodiscard]] double Height(const gp_Pnt& p) const { return gp_Vec(axes.Location(), p).Dot(gp_Vec(axes.Direction())); }
    [[nodiscard]] double Angle(const gp_Pnt& p) const {
        const gp_Vec from(axes.Location(), p);
        return std::atan2(from.Dot(gp_Vec(axes.YDirection())), from.Dot(gp_Vec(axes.XDirection())));
    }
    [[nodiscard]] double Radius(const gp_Pnt& p) const { return gp_Lin(axes.Axis()).Distance(p); }
    [[nodiscard]] gp_Vec Outwards(double angle) const {
        return gp_Vec(axes.XDirection()) * std::cos(angle) + gp_Vec(axes.YDirection()) * std::sin(angle);
    }
    [[nodiscard]] gp_Pnt At(double radius, double angle, double height) const {
        return axes.Location().Translated(Outwards(angle) * radius + gp_Vec(axes.Direction()) * height);
    }
};

/// The side that a face is, or nothing when it does not wind evenly around the axis with straight sides. `normal` points
/// out of the body.
[[nodiscard]] std::optional<Flank> FlankOf(const TopoDS_Face& face, int index, const gp_Dir& normal, const Frame& frame);

/// Puts faces together that go on into each other. Many files cut long ones into pieces.
[[nodiscard]] std::vector<Flank> JoinFlanks(const std::vector<Flank>& pieces);

} // namespace spark3d::kernel
