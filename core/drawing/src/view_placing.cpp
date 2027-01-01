// Placing views without the user: scale, free places and the standard views.
#include "spark3d/drawing/sheet_graphics.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kApart = 25.0; // Between views, with room for dimensions
constexpr double kClear = 5.0;  // Between other things

struct Room {
    double width;
    double height;
};

Room FreeRoom(const Sheet& sheet) {
    const auto [low, high] = FreeArea(sheet);
    return {high.u - low.u, high.v - low.v};
}

Vec2 SizeOf(const ViewGeometry& geometry) {
    return Sub(geometry.high, geometry.low);
}

/// The place that a view takes up on the sheet.
Area AreaOf(const Sheet& sheet, const Model& model, const View& view) {
    const auto geometry = model.Geometry(sheet, view);
    const Vec2 a = ToSheet(view, geometry->low);
    const Vec2 b = ToSheet(view, geometry->high);
    return {view.id, {std::min(a.u, b.u), std::min(a.v, b.v)}, {std::max(a.u, b.u), std::max(a.v, b.v)}};
}

/// Whether there is less than `gap` between them.
bool AreClose(const Area& a, const Area& b, double gap) {
    return a.low.u < b.high.u + gap && b.low.u < a.high.u + gap && a.low.v < b.high.v + gap && b.low.v < a.high.v + gap;
}

bool IsInFrame(const Sheet& sheet, const Area& area) {
    constexpr double kEnough = kFrameMargin - 1.0e-6;
    return area.low.u >= kEnough && area.low.v >= kEnough && area.high.u <= sheet.width - kEnough && area.high.v <= sheet.height - kEnough;
}

double LargestScale(double wide, double high, const Room& room) {
    for (const double scale : kScales) {
        if (wide * scale <= room.width && high * scale <= room.height) {
            return scale;
        }
    }
    return 0.0;
}

} // namespace

double SuggestScale(const Sheet& sheet, const Model& model, const View& base, bool withNeighbours) {
    Sheet scratch;
    View view;
    view.arrangement = base.arrangement;
    view.bodies = base.bodies;
    view.source = base.source;
    view.frame = base.frame;
    const Vec2 size = SizeOf(*model.Geometry(scratch, view));
    Room room = FreeRoom(sheet);
    double depth = 0.0;
    if (withNeighbours) {
        view.frame = {base.frame.right, Mul(TowardViewer(base.frame), -1.0)};
        depth = SizeOf(*model.Geometry(scratch, view)).v;
    }
    const double gaps = withNeighbours ? 3.0 : 2.0;
    room.width -= gaps * kApart;
    room.height -= gaps * kApart;
    const double scale = LargestScale(size.u + depth, size.v + depth, room);
    return scale > 0.0 ? scale : kScales.back();
}

Vec2 FreeCenter(const Sheet& sheet) {
    const auto [low, high] = FreeArea(sheet);
    return Middle(low, high);
}

std::vector<Area> TakenAreas(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info) {
    const auto graphics = Compose(drawing, sheet, model, info);
    std::map<int, Area> areas;
    const auto take = [&](int owner, const Vec2& at, const Vec2& half) {
        if (owner == 0) {
            return; // The frame and the title block
        }
        const Vec2 low = Sub(at, half);
        const Vec2 high = Add(at, half);
        auto& area = areas.try_emplace(owner, Area{owner, low, high}).first->second;
        area.low = {std::min(area.low.u, low.u), std::min(area.low.v, low.v)};
        area.high = {std::max(area.high.u, high.u), std::max(area.high.v, high.v)};
    };
    for (const auto& stroke : graphics.strokes) {
        for (const auto& point : stroke.curve.points) {
            take(stroke.owner, point, {});
        }
    }
    for (const auto& label : graphics.labels) {
        const double wide = TextWidth(label.text, label.height, label.bold);
        const double from = label.align == Align::Left ? 0.0 : label.align == Align::Right ? -wide
                                                                                           : -0.5 * wide;
        const Vec2 along = Polar({}, 1.0, label.angle);
        const Vec2 half{0.5 * label.height, 0.5 * label.height};
        const Vec2 start = Add(label.at, Mul(Left(along), 0.5 * label.height));
        take(label.owner, Add(start, Mul(along, from)), half);
        take(label.owner, Add(start, Mul(along, from + wide)), half);
    }
    for (const auto& area : graphics.areas) {
        take(area.owner, area.low, {});
        take(area.owner, area.high, {});
    }
    for (const auto& picture : graphics.pictures) {
        take(picture.owner, picture.low, {});
        take(picture.owner, picture.high, {});
    }
    std::vector<Area> out;
    for (const auto& [owner, area] : areas) {
        out.push_back(area);
    }
    return out;
}

bool HaveRoom(const Sheet& sheet, const Model& model, const std::vector<int>& views, const std::vector<Area>& taken) {
    const auto [low, high] = TitleBlockArea(sheet);
    std::vector<Area> others = taken;
    others.push_back({0, low, high});
    for (const int id : views) {
        const auto area = AreaOf(sheet, model, *FindView(sheet, id));
        if (!IsInFrame(sheet, area) || std::any_of(others.begin(), others.end(), [&](const Area& other) { return AreClose(area, other, kClear); })) {
            return false;
        }
        others.push_back(area);
    }
    return true;
}

double ScaleWithRoom(double wanted, const std::function<bool(double)>& hasRoom) {
    for (const double scale : kScales) {
        if (scale <= wanted * (1.0 + 1.0e-9) && scale >= 0.099 * wanted && hasRoom(scale)) {
            return scale;
        }
    }
    return wanted;
}

void MoveToFreePlace(Drawing& drawing, std::size_t sheet, int table, const Model& model, const DocumentInfo& info) {
    auto taken = TakenAreas(drawing, sheet, model, info);
    const auto own = std::find_if(taken.begin(), taken.end(), [&](const Area& area) { return area.owner == table; });
    if (own == taken.end()) {
        return;
    }
    const Area start = *own;
    taken.erase(own);
    Sheet& on = drawing.sheets[sheet];
    const auto [blockLow, blockHigh] = TitleBlockArea(on);
    const Area block{0, blockLow, blockHigh};
    const auto isFree = [&](const Area& area) {
        return IsInFrame(on, area) && !AreClose(area, block, -1.0e-6) && std::none_of(taken.begin(), taken.end(), [&](const Area& other) { return AreClose(area, other, kClear); });
    };
    // Nothing moves a table that is too large for the frame.
    const Vec2 size = Sub(start.high, start.low);
    const Vec2 room{on.width - 2.0 * kFrameMargin - size.u, on.height - 2.0 * kFrameMargin - size.v};
    if (isFree(start) || room.u < 0.0 || room.v < 0.0) {
        return;
    }
    constexpr int kSteps = 60;
    std::optional<Vec2> best;
    for (int i = 0; i <= kSteps; ++i) {
        for (int j = 0; j <= kSteps; ++j) {
            const Vec2 low{kFrameMargin + room.u * i / kSteps, kFrameMargin + room.v * j / kSteps};
            const bool isNearer = !best || Distance(low, start.low) < Distance(*best, start.low);
            if (isNearer && isFree({table, low, Add(low, size)})) {
                best = low;
            }
        }
    }
    if (best) {
        auto& at = FindTable(on, table)->at;
        at = Add(at, Sub(*best, start.low));
    }
}

Vec2 FreeCenter(const Sheet& sheet, const Model& model, const View& view, const std::vector<Area>& taken) {
    const Vec2 middle = FreeCenter(sheet);
    const Vec2 size = Mul(SizeOf(*model.Geometry(sheet, view)), view.scale);
    std::vector<Area> views;
    for (const auto& other : sheet.views) {
        views.push_back(AreaOf(sheet, model, other));
    }
    const Room room = FreeRoom(sheet);
    const Vec2 reach{0.5 * (room.width - size.u), 0.5 * (room.height - size.v)}; // How far it can go from the middle
    Vec2 best = middle;
    double nearest = std::numeric_limits<double>::max();
    constexpr int kSteps = 20;
    for (int i = -kSteps; i <= kSteps; ++i) {
        for (int j = -kSteps; j <= kSteps; ++j) {
            const Vec2 way{std::max(0.0, reach.u) * i / kSteps, std::max(0.0, reach.v) * j / kSteps};
            const Vec2 at = Add(middle, way);
            const double distance = std::hypot(way.u, way.v);
            const Area area{0, Sub(at, Mul(size, 0.5)), Add(at, Mul(size, 0.5))};
            const bool isFree = std::none_of(views.begin(), views.end(), [&](const Area& other) { return AreClose(area, other, kApart); }) &&
                                std::none_of(taken.begin(), taken.end(), [&](const Area& other) { return AreClose(area, other, kClear); });
            if (isFree && distance < nearest) {
                nearest = distance;
                best = at;
            }
        }
    }
    return best;
}

double DetailScale(double parentScale) {
    double best = kScales.front();
    for (const double scale : kScales) {
        if (scale > 1.5 * parentScale) {
            best = scale; // The last one is the smallest that enlarges enough.
        }
    }
    return best;
}

int PlaceView(Drawing& drawing, Sheet& sheet, const Model& model, View view, const Vec2& center) {
    const int id = AddView(drawing, sheet, std::move(view));
    View& placed = *FindView(sheet, id);
    placed.at = Add(placed.at, Sub(center, ToSheet(placed, model.Geometry(sheet, placed)->Center())));
    UpdateDependents(drawing, sheet); // Puts it in line with its parent.
    return id;
}

kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model) {
    View front;
    front.hiddenLines = true;
    front.scale = 0.0;
    front.frame = FrameOf(StandardView::Front);
    return AddStandardViews(drawing, sheet, model, front);
}

kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model, View front) {
    using Out = kernel::Result<bool>;
    if (model.Empty()) {
        return Out::Failure("Add a body first");
    }
    // The model keeps no geometry that is still being worked out, so each of these holds on to its own.
    const auto face = model.Geometry(sheet, front);
    if (!face->error.empty()) {
        return Out::Failure(face->error);
    }
    if (front.scale <= 0.0) {
        front.scale = SuggestScale(sheet, model, front, true);
    }
    const Vec2 size = SizeOf(*face);
    View above;
    above.arrangement = front.arrangement;
    above.source = front.source;
    above.bodies = front.bodies;
    above.frame = {front.frame.right, Mul(TowardViewer(front.frame), -1.0)};
    const double depth = SizeOf(*model.Geometry(sheet, above)).v;
    const Room room = FreeRoom(sheet);
    const double wide = (size.u + depth) * front.scale;
    const double high = (size.v + depth) * front.scale;
    if (wide > room.width || high > room.height) {
        return Out::Failure("These views do not fit on the sheet at " + ScaleText(front.scale));
    }

    // Equal space around and between the views.
    const double gapU = (room.width - wide) / 3.0;
    const double gapV = (room.height - high) / 3.0;
    const bool third = drawing.projection == Projection::ThirdAngle;
    const double bottom = FreeArea(sheet)[0].v + gapV;
    const double faceLow = third ? bottom : bottom + depth * front.scale + gapV;
    front.at = {kFrameMargin + gapU - face->low.u * front.scale, faceLow - face->low.v * front.scale};
    const int parent = AddView(drawing, sheet, front);

    const auto add = [&](const Vec2& direction, double low, bool upright) {
        View view;
        view.kind = ViewKind::Projected;
        view.hiddenLines = front.hiddenLines;
        view.tangentEdges = front.tangentEdges;
        view.threads = front.threads;
        view.shaded = front.shaded;
        view.parent = parent;
        view.scaleOfParent = true;
        view.direction = direction;
        const int id = AddView(drawing, sheet, view);
        View& placed = *FindView(sheet, id);
        const auto shown = model.Geometry(sheet, placed);
        placed.at = upright ? Vec2{front.at.u, low - shown->low.v * placed.scale} : Vec2{low - shown->low.u * placed.scale, front.at.v};
    };
    const double sideLow = kFrameMargin + gapU + size.u * front.scale + gapU;
    const double otherLow = third ? faceLow + size.v * front.scale + gapV : bottom;
    add({0.0, third ? 1.0 : -1.0}, otherLow, true);
    add({1.0, 0.0}, sideLow, false);

    View corner;
    corner.arrangement = front.arrangement;
    corner.source = front.source;
    corner.bodies = front.bodies;
    // The corner between the three straight views, whichever side of the model the first one shows.
    const Vec3 toward = Unit(Add(Add(TowardViewer(front.frame), front.frame.right), front.frame.up));
    corner.frame.right = Unit(Cross(front.frame.up, toward));
    corner.frame.up = Cross(toward, corner.frame.right);
    corner.pictorial = true;
    corner.shaded = front.shaded;
    const auto solid = model.Geometry(sheet, corner);
    const Vec2 solidSize = SizeOf(*solid);
    const Room cell{sheet.width - kFrameMargin - sideLow, depth * front.scale + gapV};
    corner.scale = std::min(front.scale, std::max(LargestScale(solidSize.u, solidSize.v, {cell.width - 10.0, cell.height - 10.0}),
                                                  kScales.back()));
    const Vec2 center{sideLow - 0.5 * gapU + 0.5 * (cell.width + 0.5 * gapU), otherLow + 0.5 * depth * front.scale};
    corner.at = Sub(center, Mul(solid->Center(), corner.scale));
    AddView(drawing, sheet, corner);
    return Out::Success(true);
}

} // namespace spark3d::drawing
