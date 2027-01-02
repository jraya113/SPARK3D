#include "first_drawing_room.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cstdlib>

namespace spark3d::drawing {

using namespace detail;

namespace {

void Take(Area& area, const Vec2& low, const Vec2& high) {
    area.low = {std::min(area.low.u, low.u), std::min(area.low.v, low.v)};
    area.high = {std::max(area.high.u, high.u), std::max(area.high.v, high.v)};
}

bool Meet(const Area& a, const Area& b) {
    constexpr double kTouch = 0.3; // mm
    return a.low.u < b.high.u - kTouch && b.low.u < a.high.u - kTouch && a.low.v < b.high.v - kTouch && b.low.v < a.high.v - kTouch;
}

Area AreaOf(const Label& label) {
    const double wide = TextWidth(label.text, label.height, label.bold);
    const double from = label.align == Align::Left ? 0.0 : label.align == Align::Right ? -wide
                                                                                       : -0.5 * wide;
    const Vec2 along = Polar({}, 1.0, label.angle);
    const Vec2 up = Mul(Left(along), label.height);
    const Vec2 start = Add(label.at, Mul(along, from));
    Area out{label.owner, start, start};
    for (const Vec2& corner : {Add(start, up), Add(start, Mul(along, wide)), Add(Add(start, up), Mul(along, wide))}) {
        Take(out, corner, corner);
    }
    return out;
}

} // namespace

SheetRoom::SheetRoom(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info, const std::vector<Area>& taken)
    : sheet_(drawing.sheets[sheet]), taken_(taken) {
    const auto graphics = Compose(drawing, sheet, model, info);
    std::map<int, int> homes;
    for (const auto& view : sheet_.views) {
        const auto geometry = model.Geometry(sheet_, view);
        views_[view.id] = {view.id, ToSheet(view, geometry->low), ToSheet(view, geometry->high)};
        homes[view.id] = view.id;
    }
    for (const auto& d : sheet_.dimensions) {
        homes[d.id] = d.view;
    }
    for (const auto& note : sheet_.notes) {
        homes[note.id] = note.view;
    }
    for (const auto& symbol : sheet_.symbols) {
        homes[symbol.id] = symbol.view;
    }
    std::map<int, Area> reach;
    const auto take = [&](int owner, const Vec2& low, const Vec2& high) {
        if (homes.contains(owner)) {
            Take(reach.try_emplace(owner, Area{owner, low, high}).first->second, low, high);
        }
    };
    for (const auto& stroke : graphics.strokes) {
        for (const auto& point : stroke.curve.points) {
            take(stroke.owner, point, point);
        }
    }
    for (const auto& label : graphics.labels) {
        const Area area = AreaOf(label);
        take(label.owner, area.low, area.high);
        if (const auto home = homes.find(label.owner); home != homes.end()) {
            texts_.push_back({label.owner, home->second, area});
        }
    }
    for (const auto& [owner, area] : reach) {
        const int home = homes.at(owner);
        lines_.push_back({owner, home, area});
        if (const auto view = views_.find(home); view != views_.end()) {
            Margins& margins = margins_[home];
            margins.low = {std::max(margins.low.u, view->second.low.u - area.low.u), std::max(margins.low.v, view->second.low.v - area.low.v)};
            margins.high = {std::max(margins.high.u, area.high.u - view->second.high.u), std::max(margins.high.v, area.high.v - view->second.high.v)};
        }
    }
}

int SheetRoom::Conflicts() const {
    int count = 0;
    const auto onTaken = [&](const Area& area) { return std::any_of(taken_.begin(), taken_.end(), [&](const Area& other) { return Meet(area, other); }); };
    const auto isOutside = [&](const Area& area) {
        constexpr double kSlack = 0.5;
        return area.low.u < kFrameMargin - kSlack || area.low.v < kFrameMargin - kSlack || area.high.u > sheet_.width - kFrameMargin + kSlack ||
               area.high.v > sheet_.height - kFrameMargin + kSlack;
    };
    for (const auto& line : lines_) {
        count += line.view != 0 && (isOutside(line.area) || onTaken(line.area)) ? 1 : 0;
    }
    for (std::size_t i = 0; i < texts_.size(); ++i) {
        const Item& text = texts_[i];
        count += static_cast<int>(std::count_if(texts_.begin() + static_cast<std::ptrdiff_t>(i) + 1, texts_.end(),
                                                [&](const Item& other) { return other.owner != text.owner && Meet(text.area, other.area); }));
        count += static_cast<int>(std::count_if(views_.begin(), views_.end(), [&](const auto& view) { return view.first != text.view && Meet(text.area, view.second); }));
    }
    for (auto view = views_.begin(); view != views_.end(); ++view) {
        count += onTaken(view->second) ? 1 : 0;
        count += static_cast<int>(std::count_if(std::next(view), views_.end(), [&](const auto& other) { return Meet(view->second, other.second); }));
    }
    return count;
}

} // namespace spark3d::drawing
