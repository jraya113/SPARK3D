#pragma once

// The steps of Compute in view_compute.cpp. Private to core/drawing.

#include "spark3d/drawing/view_geometry.hpp"

#include "bent_section.hpp"
#include "cut_views.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"
#include "view_compute.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace spark3d::drawing::detail {

/// Points along a curve, close enough to it that the paper shows no corners.
[[nodiscard]] std::vector<gp_Pnt> Sample(const BRepAdaptor_Curve& curve);

// view_lines.cpp

/// Finds out whether a place lies on a line that the view draws.
class DrawnLines {
public:
    /// `slack` is how far the lines can be from the edges that they stand for.
    explicit DrawnLines(const std::vector<DrawnCurve>& curves, double slack) : slack_(slack) {
        for (const auto& drawn : curves) {
            Box box{drawn.curve.points.front(), drawn.curve.points.front(), &drawn};
            for (const auto& p : drawn.curve.points) {
                box.low = {std::min(box.low.u, p.u), std::min(box.low.v, p.v)};
                box.high = {std::max(box.high.u, p.u), std::max(box.high.v, p.v)};
            }
            boxes_.push_back(box);
        }
    }

    [[nodiscard]] bool On(const Vec2& at, bool hidden, double within) const {
        const double reach = within + slack_;
        return std::any_of(boxes_.begin(), boxes_.end(), [&](const Box& box) {
            if ((box.drawn->line == LineClass::Hidden) != hidden || at.u < box.low.u - reach || at.v < box.low.v - reach ||
                at.u > box.high.u + reach || at.v > box.high.v + reach) {
                return false;
            }
            const auto& curve = box.drawn->curve;
            if (curve.kind == Curve::Kind::Arc && std::abs(Distance(at, curve.center) - curve.radius) > reach) {
                return false;
            }
            // The points of an arc lie on it, but the lines between them do not.
            const double slack = curve.kind == Curve::Kind::Line ? reach : reach + 2.0e-3 * std::max(curve.radius, 1.0);
            for (std::size_t i = 0; i + 1 < curve.points.size(); ++i) {
                if (Distance(at, Closest(at, curve.points[i], curve.points[i + 1])) <= slack) {
                    return true;
                }
            }
            return false;
        });
    }

private:
    struct Box {
        Vec2 low;
        Vec2 high;
        const DrawnCurve* drawn;
    };
    std::vector<Box> boxes_;
    double slack_;
};

void FindBounds(ViewGeometry& out);

/// Adds the pieces of the trails that no part covers.
void AddTrails(const std::vector<Trail>& trails, const std::vector<TopoDS_Shape>& shown, const Frame& frame, ViewGeometry& out);

/// The lines of all shapes together. The result is how far a line can be from its edge.
double AddLines(const TopoDS_Shape& all, const Frame& frame, ViewGeometry& out);

/// The outlines of the moving parts in their other positions, on top of everything.
void AddOverlays(const Cuts& cuts, const Frame& frame, ViewGeometry& out);

// view_cuts.cpp

[[nodiscard]] double Depth(const Cut& cut, const Vec3& point);

/// Takes the part of a body in front of the cutting plane away. Null when nothing is left.
[[nodiscard]] TopoDS_Shape Halved(const TopoDS_Shape& body, const Cut& cut, const Frame& frame);

[[nodiscard]] CutFace Outlined(const TopoDS_Shape& face, const Frame& frame, int body);

[[nodiscard]] std::vector<CutFace> CutFaces(const TopoDS_Shape& halved, const Cut& cut, const Frame& frame, int body);

/// Only the cut faces, without anything in front of them or behind them.
void ComputeSlices(const std::vector<Body>& bodies, const Frame& frame, const std::vector<SlicePlane>& planes, ViewGeometry& out, std::vector<ShadedShape>& faces);

/// Whether the viewer looks at this flat face, rather than along it.
[[nodiscard]] bool IsFacing(const TopoDS_Shape& face, const Frame& frame);

/// The body as a section shows it that is turned flat.
[[nodiscard]] TopoDS_Shape TurnedFlat(const Body& body, const Cut& cut, const std::vector<FlatStretch>& flat, const Frame& frame, int index, std::vector<Seam>& seams, std::vector<CutFace>& cutFaces);

/// Where a section cuts the model, for the lines of threads.
[[nodiscard]] std::vector<Opening> OpeningsOf(const Cut* cut, const std::vector<FlatStretch>& flat, const Frame& frame);

// view_edges.cpp

/// The sides of the round faces, where a view or a section draws a line without an edge.
void AddSides(const Body& body, const Frame& frame, const std::function<bool(const Vec3&)>& isLeft, const DrawnLines& lines, std::vector<SourceEdge>& out);

/// The edges of the model that a dimension can use in this view.
void AddSourceEdges(const Body& body, const Frame& frame, const std::function<bool(const Vec3&)>& isLeft, const DrawnLines& lines, std::vector<SourceEdge>& out);

/// The same as AddSourceEdges. Each edge is where the stretch puts it that shows it.
void AddTurnedEdges(const Body& body, const Frame& frame, const BentCut& cut, const std::vector<FlatStretch>& flat, const DrawnLines& lines, ViewGeometry& to);

// view_holes.cpp

/// The rim of a hole in a round face is no circle, but looks like one from where the hole comes.
void RoundRims(ViewGeometry& out);

/// Lets dimensions hold on to the circles on which holes lie.
void AddHoleCircles(ViewGeometry& out);

void AddCenterMarks(ViewGeometry& out);

/// Center lines of the round faces that are seen from the side.
void AddCenterLines(const TopoDS_Shape& shape, const Frame& frame, const DrawnLines& lines, ViewGeometry& out, const std::function<bool(const CenterLine&)>& isWanted = {});

/// The distance from `from` to the first face of the shape in a direction, or nothing.
[[nodiscard]] std::optional<double> FirstHit(IntCurvesFace_ShapeIntersector& faces, const Vec3& from, const Vec3& way);

/// Round holes that are open towards the viewer, with their counterbores and countersinks.
void AddHoles(const TopoDS_Shape& shape, const Frame& frame, ViewGeometry& out);

/// Names the threads of a body, also in its holes, which begin at `first`. Counts the holes that are the same.
void AddThreads(const Body& body, const Frame& frame, ViewGeometry& out, std::ptrdiff_t first);

/// A hole or shaft around a bend of the line is cut into pieces that are too small to have a center line of their own.
void AddSeamCenters(const std::vector<Body>& bodies, const Frame& frame, const BentCut& cut, const std::vector<FlatStretch>& flat, const DrawnLines& lines, ViewGeometry& out);

} // namespace spark3d::drawing::detail
