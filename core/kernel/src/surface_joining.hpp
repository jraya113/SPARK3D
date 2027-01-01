#pragma once

#include "spark3d/kernel/solid_from_surfaces.hpp"

#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Lin.hxx>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

// Private to core/kernel: surfaces that become the faces of a solid.
namespace spark3d::kernel::joining {

inline constexpr double kPi = std::numbers::pi;

/// A flat or round face, by its numbers
struct Piece {
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    gp_Ax3 place;
    double radius = 0.0;
    double tube = 0.0;
    double angle = 0.0; // Of a cone, from the axis to its side
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    TopoDS_Face face;
    std::string name{}; // Of the surface it comes from

    [[nodiscard]] bool IsBasic() const { return type != GeomAbs_OtherSurface; }
    [[nodiscard]] gp_Lin Axis() const { return gp_Lin(place.Axis()); }
    [[nodiscard]] double Turn() const { return u1 - u0; }
};

Piece PieceOf(const TopoDS_Face& face);
std::vector<Piece> PiecesOf(const std::vector<Shape>& surfaces, const std::vector<std::string>& names = {});
void Grow(Piece& p, double more);

/// The library finds the inside of a tube only when its seam lies at 0, so the frame turns to where the piece starts.
TopoDS_Face FaceOf(Piece p);

inline gp_Pnt OnAxis(const Piece& p, double along) { return p.place.Location().Translated(gp_Vec(p.place.Direction()) * along); }

/// Where the tip of a cone is.
inline gp_Pnt TipOf(const Piece& p) { return OnAxis(p, -p.radius / std::tan(p.angle)); }

/// Whether `b` lies on the surface of `a`, everywhere closer than `near`.
bool IsSameSurface(const Piece& a, const Piece& b, double nearBy);

std::vector<Piece> Gathered(std::vector<Piece> pieces, double tolerance);

/// The key of a closed space in `KnownSpaces`. Nothing when a side of it can't be told.
std::optional<std::uint64_t> KeyOf(const TopoDS_Shape& space, const std::vector<Piece>& pieces);

void NameItems(Joined& joined, const std::vector<Piece>& pieces);

} // namespace spark3d::kernel::joining
