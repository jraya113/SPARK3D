// Symbols that the user drew
#include "painter.hpp"

#include "spark3d/drawing/drawing.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

const OwnSymbol* FindOwnSymbol(const Drawing& drawing, int id) {
    const auto it = std::find_if(drawing.symbols.begin(), drawing.symbols.end(), [id](const OwnSymbol& each) { return each.id == id; });
    return it == drawing.symbols.end() ? nullptr : &*it;
}

int AddOwnSymbol(Drawing& drawing, const std::string& name, OwnTitleBlock shape) {
    drawing.symbols.push_back({drawing.nextId++, name, std::make_shared<const OwnTitleBlock>(std::move(shape))});
    return drawing.symbols.back().id;
}

std::optional<OwnTitleBlock> ShapeFrom(const Sheet& sheet, const Vec2& corner, const Vec2& other, const Styles& styles) {
    const Region frame{false, corner, other};
    OwnTitleBlock out;
    Vec2 low{1.0e9, 1.0e9};
    Vec2 high{-1.0e9, -1.0e9};
    const auto reach = [&](const Vec2& p) {
        low = {std::min(low.u, p.u), std::min(low.v, p.v)};
        high = {std::max(high.u, p.u), std::max(high.v, p.v)};
    };
    for (const auto& sketch : sheet.sketches) {
        std::vector<Vec2> points = sketch.points;
        if (const View* view = FindView(sheet, sketch.view)) {
            std::transform(points.begin(), points.end(), points.begin(), [&](const Vec2& p) { return ToSheet(*view, p); });
        }
        const auto curves = CurvesOf(sketch.kind, points); // None for clouds and revision marks
        const bool isInside = std::all_of(curves.begin(), curves.end(), [&](const Curve& curve) {
            return std::all_of(curve.points.begin(), curve.points.end(), [&](const Vec2& p) { return frame.Contains(p, 0.01); });
        });
        if (!isInside) {
            continue;
        }
        for (const auto& curve : curves) {
            std::for_each(curve.points.begin(), curve.points.end(), reach);
            const bool isThick = sketch.style == SketchStyle::Thick;
            if (curve.kind == Curve::Kind::Arc) {
                out.strokes.push_back({curve, isThick});
                continue;
            }
            for (std::size_t i = 0; i + 1 < curve.points.size(); ++i) {
                out.strokes.push_back({Line(curve.points[i], curve.points[i + 1]), isThick});
            }
        }
    }
    for (const auto& note : sheet.notes) {
        if (note.kind != NoteKind::Text || note.tip || !frame.Contains(note.at, 0.01)) {
            continue;
        }
        const double height = note.height > 0.0 ? note.height : TextStyleOf(styles, note.style).height;
        std::istringstream lines(note.text);
        int row = 0;
        for (std::string line; std::getline(lines, line); ++row) {
            const Vec2 at{note.at.u, note.at.v - row * height * 1.6};
            reach(at);
            reach({at.u + TextWidth(line, height), at.v + height});
            out.texts.push_back({line, at, height, 0.0, Align::Left});
        }
    }
    if (out.strokes.empty() && out.texts.empty()) {
        return std::nullopt;
    }
    for (auto& stroke : out.strokes) {
        auto& curve = stroke.curve;
        std::transform(curve.points.begin(), curve.points.end(), curve.points.begin(), [&](const Vec2& p) { return Sub(p, low); });
        curve.center = Sub(curve.center, low);
    }
    for (auto& text : out.texts) {
        text.at = Sub(text.at, low);
    }
    out.width = std::max(high.u - low.u, 0.1); // A single line has no height.
    out.height = std::max(high.v - low.v, 0.1);
    return out;
}

} // namespace spark3d::drawing
