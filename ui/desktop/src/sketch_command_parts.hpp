#pragma once

// What the files with the commands of a sketch share.

#include "spark3d/document/sketch_data.hpp"

#include <QtGlobal>

#include <cstddef>
#include <map>
#include <optional>
#include <string>

namespace spark3d::ui::desktop::detail {

using document::SketchConstraintKind;

struct ConstraintTool {
    std::optional<SketchConstraintKind> kind; // Nothing for lines on one line, which several constraints keep there
    std::size_t needs;                        // The fewest things to pick
    const char* request;
};

[[nodiscard]] inline const std::map<std::string, ConstraintTool>& ConstraintTools() {
    using Kind = SketchConstraintKind;
    static const std::map<std::string, ConstraintTool> kTools{
        {"sketch.coincident", {Kind::Coincident, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two points, or a point and a curve.")}},
        {"sketch.collinear", {std::nullopt, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.concentric", {Kind::Concentric, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two circles or arcs.")}},
        {"sketch.fix", {Kind::Fixed, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click what has to stay where it is.")}},
        {"sketch.parallel", {Kind::Parallel, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.perp", {Kind::Perpendicular, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines.")}},
        {"sketch.horiz", {Kind::Horizontal, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a line, or two points.")}},
        {"sketch.vert", {Kind::Vertical, 1, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a line, or two points.")}},
        {"sketch.tangent", {Kind::Tangent, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a circle or an arc, and what it touches.")}},
        {"sketch.symmetric", {Kind::Symmetric, 3, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two points, lines or circles, then the line between them.")}},
        {"sketch.equal", {Kind::Equal, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click two lines, or two circles or arcs.")}},
        {"sketch.midpoint", {Kind::Midpoint, 2, QT_TRANSLATE_NOOP("DesktopWorkspace", "Click a point, then a line.")}},
    };
    return kTools;
}

inline constexpr double kReach = 100000.0;

/// The switches of the Snaps panel, with the names of their settings
struct SnapSwitch {
    bool SketchSnaps::*on;
    const char* name;
    const char* text;
};

inline constexpr SnapSwitch kSnapSwitches[]{
    {&SketchSnaps::on, "on", QT_TRANSLATE_NOOP("DesktopWorkspace", "Snap while drawing")},
    {&SketchSnaps::ends, "ends", QT_TRANSLATE_NOOP("DesktopWorkspace", "Corners, ends and points")},
    {&SketchSnaps::middles, "middles", QT_TRANSLATE_NOOP("DesktopWorkspace", "Midpoints of lines")},
    {&SketchSnaps::centers, "centers", QT_TRANSLATE_NOOP("DesktopWorkspace", "Centers of circles and arcs")},
    {&SketchSnaps::quadrants, "quadrants", QT_TRANSLATE_NOOP("DesktopWorkspace", "Quadrants of circles and arcs")},
    {&SketchSnaps::crossings, "crossings", QT_TRANSLATE_NOOP("DesktopWorkspace", "Intersections")},
    {&SketchSnaps::curves, "curves", QT_TRANSLATE_NOOP("DesktopWorkspace", "Anywhere on a curve")},
    {&SketchSnaps::model, "model", QT_TRANSLATE_NOOP("DesktopWorkspace", "Also on edges of the model")},
};

} // namespace spark3d::ui::desktop::detail
