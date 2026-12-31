// What is under a click on the sheet, and where the click snaps to.
#include "drawing_canvas.hpp"

#include "drawing_canvas_parts.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Anchor;
using drawing::AnchorKind;
using drawing::View;
using kernel::Vec2;

namespace {

constexpr double kReachPixels = 9.0;

double DistanceToSegment(const Vec2& at, const Vec2& from, const Vec2& to) {
    const Vec2 along = Minus(to, from);
    const double square = along.u * along.u + along.v * along.v;
    const Vec2 way = Minus(at, from);
    const double t = square > 0.0 ? std::clamp((way.u * along.u + way.v * along.v) / square, 0.0, 1.0) : 0.0;
    return Length({way.u - t * along.u, way.v - t * along.v});
}

} // namespace

std::shared_ptr<const drawing::ViewGeometry> DrawingCanvas::GeometryOf(const View& view) const {
    return model_->Geometry(CurrentSheet(), view);
}

double DrawingCanvas::Reach() const { return reach_ * kReachPixels / scale_; }

const View* DrawingCanvas::ViewAt(const Vec2& at) const {
    constexpr double kAround = 4.0; // mm
    const auto& views = CurrentSheet().views;
    for (auto it = views.rbegin(); it != views.rend(); ++it) {
        const auto geometry = GeometryOf(*it);
        const Vec2 low = drawing::ToSheet(*it, geometry->low);
        const Vec2 high = drawing::ToSheet(*it, geometry->high);
        if (at.u > low.u - kAround && at.v > low.v - kAround && at.u < high.u + kAround && at.v < high.v + kAround) {
            return &*it;
        }
    }
    return nullptr;
}

int DrawingCanvas::ItemAt(const Vec2& at) const {
    const auto& sheet = CurrentSheet();
    const auto isView = [&](int id) { return drawing::FindView(sheet, id) != nullptr; };
    for (const auto& label : graphics_.labels) {
        if (label.owner == 0 || isView(label.owner)) {
            continue;
        }
        const Vec2 way = Minus(at, label.at);
        const double along = way.u * std::cos(label.angle) + way.v * std::sin(label.angle);
        const double above = way.v * std::cos(label.angle) - way.u * std::sin(label.angle);
        const double width = drawing::TextWidth(label.text, label.height, label.bold);
        const double start = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? -0.5 * width
                                                                                                               : -width;
        if (along > start - 1.0 && along < start + width + 1.0 && above > -1.5 && above < label.height + 1.0) {
            return label.owner;
        }
    }
    for (const auto& area : graphics_.areas) {
        if (at.u > area.low.u && at.v > area.low.v && at.u < area.high.u && at.v < area.high.v) {
            return area.owner;
        }
    }
    int best = 0;
    double closest = Reach();
    for (const auto& stroke : graphics_.strokes) {
        if (stroke.owner == 0 || isView(stroke.owner)) {
            continue;
        }
        const auto& points = stroke.curve.points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            if (const double distance = DistanceToSegment(at, points[i], points[i + 1]); distance < closest) {
                closest = distance;
                best = stroke.owner;
            }
        }
    }
    for (const auto& guide : graphics_.guides) {
        if (const double distance = DistanceToSegment(at, guide.from, guide.to); distance < closest) {
            closest = distance;
            best = guide.owner;
        }
    }
    if (best != 0) {
        return best;
    }
    for (const auto& picture : sheet.pictures) {
        if (at.u > picture.at.u && at.v > picture.at.v && at.u < picture.at.u + picture.width && at.v < picture.at.v + picture.height) {
            return picture.id;
        }
    }
    const View* view = ViewAt(at);
    return view ? view->id : 0;
}

std::optional<Anchor> DrawingCanvas::AnchorAt(const View& view, const Vec2& at) const {
    const auto geometry = GeometryOf(view);
    const Vec2 place = drawing::FromSheet(view, at);
    const double reach = Reach() / view.scale;
    const auto anchor = drawing::PickAnchor(*geometry, place, reach, view.hiddenLines);
    // The circle on which holes lie runs close to them. It only wins when the pointer is on it and not at a hole.
    if (view.pictorial || (anchor && Length(Minus(place, anchor->last)) < 0.5 * reach)) {
        return anchor;
    }
    const auto ring = drawing::PickHoleCircle(*geometry, place, 0.5 * reach);
    if (!ring) {
        return anchor;
    }
    // Only where the user sees it: as a setting of the view, or drawn by hand.
    const auto* circle = geometry->Find(ring->body, ring->edge);
    const auto& centers = CurrentSheet().centers;
    const bool isShown = (view.centerMarks && view.centers.patterns) || std::any_of(centers.begin(), centers.end(), [&](const drawing::CenterItem& item) {
                             const auto hole = item.kind == drawing::CenterKind::Pattern && item.view == view.id && !item.anchors.empty() ? drawing::Locate(*geometry, item.anchors.front()) : std::nullopt;
                             return hole && std::abs(Length(Minus(hole->from, circle->center)) - circle->radius) < 0.02;
                         });
    return isShown ? ring : anchor;
}

bool DrawingCanvas::IsOnLine(const View& view, const Vec2& at) const {
    const Vec2 place = drawing::FromSheet(view, at);
    const double reach = Reach() / view.scale;
    const auto geometry = GeometryOf(view);
    return std::any_of(geometry->curves.begin(), geometry->curves.end(), [&](const drawing::DrawnCurve& drawn) {
        if ((drawn.line == drawing::LineClass::Hidden && !view.hiddenLines) || (drawn.line == drawing::LineClass::Tangent && !view.tangentEdges)) {
            return false;
        }
        const auto& points = drawn.curve.points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            if (DistanceToSegment(place, points[i], points[i + 1]) < reach) {
                return true;
            }
        }
        return false;
    });
}

Vec2 DrawingCanvas::SnapCut(const View& view, const Vec2& at) const {
    const auto geometry = GeometryOf(view);
    const double reach = Reach() / view.scale;
    Vec2 out = drawing::FromSheet(view, at);
    // A line that is nearly level or upright becomes exactly so.
    std::optional<double> level;
    std::optional<double> upright;
    if (!clicks_.empty()) {
        const Vec2 way = Minus(out, clicks_.back());
        const double lean = std::tan(4.0 * std::numbers::pi / 180.0);
        if (std::abs(way.v) < std::max(lean * std::abs(way.u), 0.5 * reach) && std::abs(way.u) > std::abs(way.v)) {
            level = clicks_.back().v;
        } else if (std::abs(way.u) < std::max(lean * std::abs(way.v), 0.5 * reach)) {
            upright = clicks_.back().u;
        }
    }
    const auto anchor = drawing::PickAnchor(*geometry, out, reach, view.hiddenLines);
    if (anchor && anchor->kind != AnchorKind::Whole && !level && !upright) {
        return anchor->last;
    }
    // In line with the middle of a hole or of the whole view, so that a cut goes through it.
    double bestU = reach;
    double bestV = reach;
    const Vec2 raw = out;
    const auto lineUp = [&](const Vec2& with) {
        if (std::abs(raw.u - with.u) < bestU) {
            bestU = std::abs(raw.u - with.u);
            out.u = with.u;
        }
        if (std::abs(raw.v - with.v) < bestV) {
            bestV = std::abs(raw.v - with.v);
            out.v = with.v;
        }
    };
    for (const auto& mark : geometry->marks) {
        lineUp(mark.at);
    }
    lineUp(geometry->Center());
    return {upright.value_or(out.u), level.value_or(out.v)};
}

std::optional<Vec2> DrawingCanvas::TipOf(int id) const {
    const auto& sheet = CurrentSheet();
    if (const auto* note = drawing::FindNote(sheet, id); note && note->tip) {
        return drawing::ToSheet(*drawing::FindView(sheet, note->view), *note->tip);
    }
    if (const auto* symbol = drawing::FindSymbol(sheet, id); symbol && symbol->view != 0) {
        if (const auto* own = std::get_if<drawing::OwnSign>(&symbol->sign); own && !own->hasLeader) {
            return std::nullopt;
        }
        return drawing::ToSheet(*drawing::FindView(sheet, symbol->view), symbol->tip);
    }
    return std::nullopt;
}

Vec2 DrawingCanvas::SnapSketch(const Vec2& at) const {
    const View* view = ToolView();
    if (!view && clicks_.empty()) {
        view = ViewAt(at);
    }
    const double reach = Reach() / (view ? view->scale : 1.0);
    const Vec2 raw = view ? drawing::FromSheet(*view, at) : at;
    if (view) {
        const auto anchor = drawing::PickAnchor(*GeometryOf(*view), raw, reach, view->hiddenLines, drawing::PickFirst::Points);
        if (anchor && anchor->kind != AnchorKind::Whole) {
            return anchor->last;
        }
    }
    if (!clicks_.empty() && (tool_ == Tool::SheetLine || tool_ == Tool::SheetArc || tool_ == Tool::Magnet)) {
        if (tool_ == Tool::SheetLine && Length(Minus(raw, clicks_.front())) < reach) {
            return clicks_.front(); // Closes the shape
        }
        const Vec2 way = Minus(raw, clicks_.back());
        const double lean = std::tan(4.0 * std::numbers::pi / 180.0);
        if (std::abs(way.v) < lean * std::abs(way.u)) {
            return {raw.u, clicks_.back().v};
        }
        if (std::abs(way.u) < lean * std::abs(way.v)) {
            return {clicks_.back().u, raw.v};
        }
    }
    return raw;
}

} // namespace spark3d::ui::desktop
