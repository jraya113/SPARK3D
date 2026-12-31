#pragma once

// Works out what a view shows. Private to core/drawing.

#include "spark3d/drawing/view_geometry.hpp"

#include "bent_section.hpp"
#include "cut_views.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "view_print.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <array>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::drawing::detail {

/// Two places on the paper that are closer than this are the same one, in mm of the model.
inline constexpr double kSame = 1.0e-5;

inline Vec3 From(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }
inline Vec3 From(const gp_Dir& d) { return {d.X(), d.Y(), d.Z()}; }
inline gp_Pnt Point(const Vec3& p) { return {p.x, p.y, p.z}; }
inline gp_Dir Direction(const Vec3& d) { return {d.x, d.y, d.z}; }

/// The plane that a section view cuts along, and which side of it goes.
struct Cut {
    Vec3 at{};
    Vec3 toward{}; // To the viewer. Everything on this side is taken away.
    std::optional<BentCut> bent{}; // Instead of the plane
};

/// All that a view leaves out.
struct Cuts {
    std::optional<Cut> half;
    std::vector<BreakOut> breakOuts;
    std::vector<SlicePlane> slices;
    std::vector<std::shared_ptr<const std::vector<TopoDS_Shape>>> overlays; // The parts that move, where they go
    std::set<std::string> whole{};                                                // The bodies that nothing is cut from
};

struct Body {
    std::string id;
    TopoDS_Shape shape;
    std::vector<std::string> edgeIds;
    std::array<double, 3> color;
    std::vector<PlacedThread> threads{};
    bool staysWhole = false;
};

/// The way of a part from where it belongs to where it is drawn, in the model.
struct Trail {
    Vec3 from{};
    Vec3 to{};
};

/// `faces` gets the shapes that the view shows.
[[nodiscard]] ViewGeometry Compute(const std::vector<Body>& bodies, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts, std::vector<ShadedShape>& faces);

// The name of a view, for keeping it

void NoteCuts(ViewPrint& print, const Cuts& cuts);

/// Everything of a body that Compute uses, but for its shape. Its color only counts for shading.
void NoteBody(ViewPrint& print, const Body& body);

[[nodiscard]] std::string Key(const Frame& frame, const Cuts& cuts);

// Views that are made without the search for hidden lines

/// The edges of a flat pattern get names of their own. The names hold the number of edges, so that a
/// dimension on a part that has changed is lost rather than on another edge.
[[nodiscard]] ViewGeometry Unfolded(const FlatSheet& sheet);

/// Keeps what lies in a circle or a rectangle, for a detail view or a cropped one.
[[nodiscard]] ViewGeometry Clip(const ViewGeometry& parent, const Region& region);

} // namespace spark3d::drawing::detail
