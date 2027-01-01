#include "part_fit.hpp"

#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace spark3d::viewport {

std::optional<select::Fit> FitOfBox(const Box& box, const gp_Trsf* move, const select::View& view,
                                    const select::Window& window) {
    using select::Fit;
    if (box.empty) {
        return Fit::Gone;
    }
    bool allBehind = true;
    std::array<bool, 2> allCut{true, true}; // By each plane
    std::array<bool, 2> allKept{true, true};
    bool allInFront = true;
    select::Window around{};
    for (int corner = 0; corner < 8; ++corner) {
        const Point at{(corner & 1) != 0 ? box.high[0] : box.low[0], (corner & 2) != 0 ? box.high[1] : box.low[1],
                       (corner & 4) != 0 ? box.high[2] : box.low[2]};
        const select::Seen seen = view.See(Moved(at, move));
        allBehind = allBehind && seen.front < 0.0;
        allCut = {allCut[0] && seen.side < 0.0, allCut[1] && seen.side2 < 0.0};
        allKept = {allKept[0] && seen.side >= 0.0, allKept[1] && seen.side2 >= 0.0};
        allInFront = allInFront && seen.front >= 0.0;
        if (!allInFront) {
            continue;
        }
        const select::ScreenPoint p = view.OnScreen(seen);
        around = corner == 0 ? select::Window{p.x, p.y, p.x, p.y}
                             : select::Window{std::min(around.x0, p.x), std::min(around.y0, p.y), std::max(around.x1, p.x),
                                              std::max(around.y1, p.y)};
    }
    if (allBehind || (view.either ? allCut[0] && allCut[1] : allCut[0] || allCut[1])) {
        return Fit::Gone;
    }
    if (!allInFront || !(view.either ? allKept[0] || allKept[1] : allKept[0] && allKept[1])) {
        return std::nullopt;
    }
    if (around.x0 >= window.x0 && around.x1 <= window.x1 && around.y0 >= window.y0 && around.y1 <= window.y1) {
        return Fit::In;
    }
    if (around.x1 < window.x0 || around.x0 > window.x1 || around.y1 < window.y0 || around.y0 > window.y1) {
        return Fit::Out;
    }
    return std::nullopt;
}

std::vector<PickPart> LinesOf(const SketchGeometry& sketch) {
    std::vector<PickPart> parts;
    for (const auto& line : sketch.lines) {
        PickPart part;
        for (const auto& p : line) {
            part.points.push_back({p.x, p.y, p.z});
            part.box.Add(part.points.back());
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

select::Fit PartFitter::FitOfPart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                  const select::Window& window, bool touching) {
    using select::Fit;
    if (const auto quick = FitOfBox(part.box, move, view, window)) {
        return *quick;
    }
    scratch_.clear();
    for (const Point& p : part.points) {
        scratch_.push_back(view.See(Moved(p, move)));
    }
    bool any = false;
    // True when the answer is clear.
    const auto decides = [&](const select::Seen* corners, int count) {
        const Fit fit = select::FitOf(corners, count, view, window, touching);
        any = any || fit == Fit::In;
        return fit == (touching ? Fit::In : Fit::Out);
    };
    const Fit decided = touching ? Fit::In : Fit::Out;
    for (const auto& triangle : part.triangles) {
        const std::array<select::Seen, 3> corners{scratch_[static_cast<std::size_t>(triangle[0])],
                                                  scratch_[static_cast<std::size_t>(triangle[1])],
                                                  scratch_[static_cast<std::size_t>(triangle[2])]};
        if (decides(corners.data(), 3)) {
            return decided;
        }
    }
    for (std::size_t i = 0; part.triangles.empty() && i + 1 < scratch_.size(); ++i) {
        if (decides(&scratch_[i], 2)) {
            return decided;
        }
    }
    if (part.triangles.empty() && scratch_.size() == 1 && decides(scratch_.data(), 1)) {
        return decided;
    }
    return any ? Fit::In : touching ? Fit::Out
                                    : Fit::Gone;
}

select::Fit PartFitter::FitOfParts(const std::vector<PickPart>& parts, const gp_Trsf* move, const select::View& view,
                                   const select::Window& window, bool touching) {
    using select::Fit;
    bool any = false;
    for (const PickPart& part : parts) {
        if (part.points.empty()) {
            continue;
        }
        const Fit fit = FitOfPart(part, move, view, window, touching);
        if (fit == (touching ? Fit::In : Fit::Out)) {
            return fit;
        }
        any = any || fit == Fit::In;
    }
    return any ? Fit::In : touching ? Fit::Out
                                    : Fit::Gone;
}

std::optional<select::Beside> PartFitter::BesidePart(const PickPart& part, const gp_Trsf* move, const select::View& view,
                                                     double x, double y) {
    scratch_.clear();
    for (const Point& p : part.points) {
        scratch_.push_back(view.See(Moved(p, move)));
    }
    std::optional<select::Beside> best;
    for (std::size_t i = 0; i + 1 < scratch_.size(); ++i) {
        const auto beside = select::BesideLine(scratch_[i], scratch_[i + 1], view, x, y);
        if (beside && (!best || beside->distance < best->distance)) {
            best = beside;
        }
    }
    return best;
}

std::optional<select::Beside> PartFitter::BesideSketch(const SketchGeometry& sketch, const select::View& view, double x, double y) {
    std::optional<select::Beside> best;
    for (const PickPart& part : LinesOf(sketch)) {
        const auto beside = BesidePart(part, nullptr, view, x, y);
        if (beside && (!best || beside->distance < best->distance)) {
            best = beside;
        }
    }
    return best;
}

} // namespace spark3d::viewport
