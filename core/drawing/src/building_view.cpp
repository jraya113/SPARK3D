#include "spark3d/drawing/building_view.hpp"

#include "painter.hpp"
#include "spark3d/drawing/view_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kLineStep = 1.6; // From one line of a label to the next, in heights of its letters

} // namespace

Frame FrameOf(const BuildingView& view) {
    if (view.kind == BuildingView::Kind::Plan || view.kind == BuildingView::Kind::Ceiling) {
        return {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    }
    const double angle = view.direction * std::numbers::pi / 180.0;
    const auto exact = [](double value) { return std::abs(value - std::round(value)) < 1.0e-12 ? std::round(value) : value; };
    return {{exact(std::sin(angle)), -exact(std::cos(angle)), 0.0}, {0.0, 0.0, 1.0}};
}

std::string KeyOf(const BuildingView& view, double scale) {
    std::ostringstream text;
    text.precision(12);
    text << "building " << static_cast<int>(view.kind) << ' ' << view.cutHeight << ' ' << view.at.x << ' ' << view.at.y << ' ' << view.at.z << ' ' << view.direction << ' '
         << view.depth << ' ' << view.rooms << view.marks << view.axes << view.hatch << view.site << static_cast<int>(view.phase) << ' ' << scale << ' ' << view.level;
    return text.str();
}

bool ShowsBuilding(const Sheet& sheet, const View& view) {
    const View* at = &view;
    while (at && !at->building && at->parent != 0) {
        at = FindView(sheet, at->parent);
    }
    return at && at->building;
}

Vec2 HalfSizeOf(const BuildingLabel& label) {
    double wide = 0.0;
    for (const auto& line : label.lines) {
        wide = std::max(wide, TextWidth(line, label.height));
    }
    const Vec2 text{0.5 * wide, 0.5 * label.height * (1.0 + kLineStep * static_cast<double>(std::max<std::size_t>(1, label.lines.size()) - 1))};
    constexpr double kGap = 1.0;
    switch (label.outline) {
    case BuildingLabel::Outline::Circle: {
        const double radius = std::max(4.5, std::hypot(text.u, text.v) + 0.5 * kGap);
        return {radius, radius};
    }
    case BuildingLabel::Outline::Box:
        return {text.u + kGap, text.v + kGap};
    default:
        return text;
    }
}

ViewGeometry UnfinishedBuilding(const BuildingPainter& painter, const BuildingView& view) {
    ViewGeometry out;
    out.pending = true;
    constexpr double kGuess = 10000.0;
    const auto [low, high] = painter.bounds().value_or(std::pair(Vec3{}, Vec3{kGuess, kGuess, kGuess}));
    const Frame frame = FrameOf(view);
    bool isFirst = true;
    for (const double x : {low.x, high.x}) {
        for (const double y : {low.y, high.y}) {
            for (const double z : {low.z, high.z}) {
                const Vec2 at = Project(frame, {x, y, z});
                out.low = isFirst ? at : Vec2{std::min(out.low.u, at.u), std::min(out.low.v, at.v)};
                out.high = isFirst ? at : Vec2{std::max(out.high.u, at.u), std::max(out.high.v, at.v)};
                isFirst = false;
            }
        }
    }
    return out;
}

void DrawLabels(const View& view, const ViewGeometry& geometry, SheetGraphics& out) {
    Painter paint(out, view.id);
    for (const auto& label : geometry.labels) {
        if (IsLeftOut(view, label.at)) {
            continue;
        }
        const Vec2 at = ToSheet(view, label.at);
        const Vec2 half = HalfSizeOf(label);
        if (label.outline == BuildingLabel::Outline::Circle) {
            paint.Draw(Pen::Thin, Arc(at, half.u, 0.0, 2.0 * std::numbers::pi));
        } else if (label.outline == BuildingLabel::Outline::Box) {
            paint.Box(Pen::Thin, Sub(at, half), Add(at, half));
        }
        const double step = kLineStep * label.height;
        double base = at.v + 0.5 * step * static_cast<double>(label.lines.size() - 1) - 0.5 * label.height;
        for (const auto& line : label.lines) {
            paint.Text(line, {at.u, base}, label.height, Align::Center);
            base -= step;
        }
    }
}

} // namespace spark3d::drawing
