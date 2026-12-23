#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

/// A cutting line with bends. What lies between it and the viewer is taken away.
struct BentCut {
    Frame parent{};           // Of the view that the line is drawn in
    std::vector<Vec2> line{}; // In the coordinates of that view
    Vec2 viewer{};            // Unit vector in it, from the line to the viewer of the section
    bool unfolds = false;     // Stretches on a slant are turned flat
};

/// Whether the cut takes this point of the model away. A point on the line itself stays.
[[nodiscard]] bool IsTaken(const BentCut& cut, const Vec3& point);

struct BentResult {
    TopoDS_Shape shape;                                // Null when nothing is left
    std::vector<std::vector<TopoDS_Shape>> faces; // The cut faces, by the stretch of the line
};
/// Throws Standard_Failure when that is not possible.
[[nodiscard]] BentResult CutAlong(const TopoDS_Shape& shape, const BentCut& cut);

/// The outlines of the cut faces of all bodies, by the stretch of the line, in the coordinates of the section.
using StretchOutlines = std::vector<std::vector<std::pair<Vec2, Vec2>>>;

/// A section does not show where its line bends: takes the edges there away. In the middle of a half section
/// a center line takes their place.
void HideBends(const BentCut& cut, const Frame& section, const StretchOutlines& outlines, double slack, ViewGeometry& out);

// --- Turned flat ---

/// What one stretch of the line shows: all that lies behind it, between its ends. It is turned square to the
/// viewer and put beside the stretch before it.
struct FlatStretch {
    Vec2 start{};           // In the view that the line is drawn in
    Vec2 along{};           // Unit vector
    double from = 0.0;      // Where it goes, along the section from the start of the line
    double to = 0.0;
    bool openStart = false; // It goes on without an end there
    bool openEnd = false;
    bool isWhole = false;   // Nothing is cut: the open side of a half section
    gp_Trsf motion{};       // Of the model
};
/// The stretches along the viewer have no width, so they are not among them.
[[nodiscard]] std::vector<FlatStretch> FlatStretches(const BentCut& cut);
/// How far a point is along the turned section, from the start of the line.
[[nodiscard]] double AlongFlat(const BentCut& cut, const Vec3& turned);
/// Whether a stretch still shows this point, which is where the motion of the stretch has brought it.
[[nodiscard]] bool Shows(const BentCut& cut, const FlatStretch& stretch, const Vec3& turned);
/// The piece of the shape that a stretch shows, already turned. Null when there is none. Throws Standard_Failure
/// when the shape cannot be cut.
[[nodiscard]] TopoDS_Shape PieceOf(const TopoDS_Shape& shape, const BentCut& cut, const FlatStretch& stretch);

/// Where two stretches meet, what each of them shows on the line between them.
struct Seam {
    double at = 0.0; // As FlatStretch::to
    struct Side {
        std::vector<std::pair<Vec2, Vec2>> cut;             // Outlines of the cut faces
        std::vector<std::pair<Vec2, Vec2>> material;        // From the lowest to the highest place of each face there
    };
    Side before{};
    Side after{};
    bool isOpen = false; // One side is not cut, so a center line goes there
};
/// Adds what a turned piece has at the end of its stretch.
void AddToSeam(const TopoDS_Shape& piece, const BentCut& cut, const Frame& section, double at, std::vector<std::pair<Vec2, Vec2>>& material);
/// The same as HideBends, for a section that is turned flat.
void HideSeams(const BentCut& cut, const Frame& section, const std::vector<Seam>& seams, double slack, ViewGeometry& out);

} // namespace spark3d::drawing::detail
