#pragma once

// How a face goes on across one of its edges. Private to core/kernel.

#include "occt_helpers.hpp"

#include <Geom2d_Curve.hxx>
#include <Geom_Surface.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pnt2d.hxx>

#include <array>
#include <optional>
#include <vector>

namespace spark3d::kernel {

/// A point on a face with everything up to the third derivatives.
struct SurfaceSpot {
    gp_Pnt at;
    gp_Vec u, v, uu, uv, vv, uuu, uuv, uvv, vvv;
    gp_Dir normal; // Of the surface, whichever way the face is turned

    /// The normal parts that a curve in the surface has in its second and third derivative, when its
    /// first is `first` and the parts of the other two along the surface are given. `first` must lie
    /// in the tangent plane. Returns the whole derivatives.
    [[nodiscard]] std::array<gp_Vec, 3> Follow(const gp_Vec& first, const gp_Vec& second, const gp_Vec& third) const;

private:
    /// The steps in u and v that move along `way`, which counts without its normal part.
    [[nodiscard]] gp_XY Steps(const gp_Vec& way) const;
};
[[nodiscard]] std::optional<SurfaceSpot> SpotOn(const Geom_Surface& surface, const gp_Pnt2d& uv);

/// An edge as the border of one face.
struct FaceBorder {
    TopoDS_Edge edge; // Turned as in the face
    TopoDS_Face face;
    occ::handle<Geom_Surface> surface;
    occ::handle<Geom2d_Curve> trace;
    double first = 0.0;
    double last = 0.0;

    struct Point {
        SurfaceSpot spot;
        gp_Dir along; // The edge, as the face has it
        gp_Dir ahead; // Away from the face, square to the edge
    };
    [[nodiscard]] std::optional<Point> At(double parameter) const;
};
/// The faces beside an edge, each once. None for an edge without length.
[[nodiscard]] std::vector<FaceBorder> BordersOf(const TopoDS_Shape& body, const TopoDS_Edge& edge);

} // namespace spark3d::kernel
