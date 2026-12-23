#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::drawing::detail {

/// A thread on a round face, with its place in the model.
struct PlacedThread {
    std::string name;
    Vec3 at{};    // On the axis
    Vec3 along{}; // Unit vector
    double diameter = 0.0; // Of the face
    double length = 0.0;   // 0 when it covers the whole face
    double depth = 0.0;    // As in ModelThread
    bool isHole = false;
    bool isCut = false;    // Its groove is in the solid
    double other = 0.0;    // The diameter that the face does not have: the core of a shaft, the outside in a hole
    double pitch = 0.0;
    Vec3 from{};           // On the axis, where the thread starts and ends
    Vec3 to{};
    bool stops = false;    // At its end, material or the smooth rest of the face follows

    void Move(const gp_Trsf& motion);
    [[nodiscard]] Vec3 Middle() const;
};
[[nodiscard]] std::vector<PlacedThread> PlacedThreads(const TopoDS_Shape& shape, const std::vector<ModelThread>& threads);

/// How deep the model is cut open in a part of a view.
struct Opening {
    std::optional<double> level{}; // Of the cut, along the direction to the viewer. Nothing when it is not cut
    bool isSlanted = false;        // The cut is not square to the viewer, so threads there have no lines
    std::function<bool(const Vec2&)> isHere{}; // Nothing for all of the view
};

/// Works out the lines of the threads. `all` is what the view shows, already cut. Where several openings cover a
/// place, the last one counts.
[[nodiscard]] std::vector<ThreadLine> ThreadLinesOf(const std::vector<PlacedThread>& threads, const TopoDS_Shape& all, const Frame& frame,
                                                    const std::vector<Opening>& openings);

} // namespace spark3d::drawing::detail
