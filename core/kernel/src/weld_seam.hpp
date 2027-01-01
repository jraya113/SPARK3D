#pragma once

// Where welds are. Private to core/kernel.

#include "occt_helpers.hpp"
#include "spark3d/kernel/weld_beads.hpp"

#include <Geom_Curve.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <optional>
#include <vector>

namespace spark3d::kernel::weld {

inline constexpr double kTouch = 1.0e-4; // Faces that are nearer than this meet, in mm

/// Of a point or a direction.
template <typename T>
[[nodiscard]] Vec3 ToVec3(const T& of) {
    return {of.X(), of.Y(), of.Z()};
}

/// A part of a curve along which two faces meet. It runs from `from` to `to`, which can be the smaller one.
struct Seam {
    Handle(Geom_Curve) curve;
    double from = 0.0;
    double to = 1.0;
    TopoDS_Face first;
    TopoDS_Face second;
    double gap = 0.0;

    [[nodiscard]] double Length() const;
    /// The way that it runs at a parameter.
    [[nodiscard]] gp_Vec WayAt(double parameter) const;
    /// The parameter at this length from the start.
    [[nodiscard]] double At(double along) const;
};

/// Seams that follow each other.
struct Chain {
    std::vector<Seam> seams;
    bool isClosed = false;
    [[nodiscard]] double Length() const;
};

/// A look along the seam at one place.
struct Station {
    gp_Pnt root;
    gp_Vec along;
    gp_Vec first;  // On the first face, away from the second one
    gp_Vec second; // On the second face, away from the first one
    [[nodiscard]] double Angle() const { return first.Angle(second); }
};

/// Nothing where the faces lie in one plane.
[[nodiscard]] std::optional<Station> StationAt(const Seam& seam, double parameter);

/// The normal of the surface under a face, out of the material.
[[nodiscard]] std::optional<gp_Vec> NormalAt(const TopoDS_Face& face, const gp_Pnt& at);
[[nodiscard]] double DistanceTo(const TopoDS_Shape& shape, const gp_Pnt& at);
/// The point of the surface under `face` that is nearest, also outside its borders.
[[nodiscard]] gp_Pnt OnSurface(const TopoDS_Face& face, const gp_Pnt& at);

struct Corners {
    std::vector<Chain> chains;
    std::vector<Chain> back; // At the back of the wall
    bool isSwapped = false;  // The second part is the wall, so it is the first one in the seams
};
/// The inside corners between the faces of two parts. All around, the whole ring that the faces belong to.
[[nodiscard]] Result<Corners> FindCorners(const WeldFaces& first, const WeldFaces& second, const FilletBead& bead);

/// The same for faces that lie beside each other, such as the tops of two plates. The seams are on the edges of the
/// first part, and `gap` is the distance from there to the second one.
[[nodiscard]] Result<Corners> FindButts(const WeldFaces& first, const WeldFaces& second, double mostGap, bool allAround);

/// How thick the part is under a face of `body`, by the nearest face at its back.
[[nodiscard]] std::optional<double> ThicknessUnder(const Shape& body, const TopoDS_Face& face);

/// The pieces of a weld. A piece does not go around a sharp corner.
[[nodiscard]] std::vector<Chain> PiecesOf(const Chain& chain, const WeldSpans& spans, bool isBack);

/// Whether the seam `next` goes on in the direction of `seam`.
[[nodiscard]] bool GoesOn(const Seam& seam, const Seam& next);

} // namespace spark3d::kernel::weld
