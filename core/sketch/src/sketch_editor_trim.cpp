// Trim, Extend, Split and Offset.
#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_geometry.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::sketch {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;

EditError SketchEditor::Trim(int curveId, const Vec2& at) {
    return Edit([&]() -> EditError {
        const SketchCurve curve = CurveRef(curveId);
        if (curve.fixed) {
            return kProjected;
        }
        if (!IsLine(curve) && !IsRound(curve)) {
            return "Trim works on lines, circles and arcs";
        }
        const auto shape = Geometry(curveId);
        const auto crossings = Crossings(shape, curveId);
        const double clicked = ParameterAt(shape, at);
        std::optional<std::pair<double, int>> below;
        std::optional<std::pair<double, int>> above;
        for (const auto& crossing : crossings) {
            if (crossing.first <= clicked) {
                below = crossing;
            } else if (!above) {
                above = crossing;
            }
        }
        if (curve.kind == SketchCurveKind::Circle) {
            if (crossings.size() < 2) {
                return Remove({{}, {curveId}, {}});
            }
            below = below ? below : crossings.back();
            above = above ? above : crossings.front();
            const int start = NewPointOn(PointAt(shape, above->first), above->second);
            const int end = NewPointOn(PointAt(shape, below->first), below->second);
            auto& arc = CurveRef(curveId);
            arc.kind = SketchCurveKind::Arc;
            arc.points = {curve.points[0], start, end};
            arc.radius = 0.0;
            DropDangling({});
            return {};
        }
        if (!below && !above) {
            return Remove({{}, {curveId}, {}});
        }
        const std::size_t first = curve.kind == SketchCurveKind::Arc ? 1 : 0;
        const int oldEnd = curve.points[first + 1];
        std::vector<int> loose;
        if (below && above) {
            SketchCurve rest = curve;
            rest.points[first] = NewPointOn(PointAt(shape, above->first), above->second);
            rest.points[first + 1] = oldEnd;
            const int restId = AddCurve(rest);
            CurveRef(curveId).points[first + 1] = NewPointOn(PointAt(shape, below->first), below->second);
            // Both pieces keep lying on one line, or on one circle.
            TryConstrain(curve.kind == SketchCurveKind::Line
                             ? SketchConstraint{0, SketchConstraintKind::Parallel, {}, {curveId, restId}, 0.0, false}
                             : SketchConstraint{0, SketchConstraintKind::Equal, {}, {curveId, restId}, 0.0, false});
        } else if (below) {
            loose.push_back(oldEnd);
            CurveRef(curveId).points[first + 1] = NewPointOn(PointAt(shape, below->first), below->second);
        } else {
            loose.push_back(curve.points[first]);
            CurveRef(curveId).points[first] = NewPointOn(PointAt(shape, above->first), above->second);
        }
        DropDangling(loose);
        return {};
    });
}

EditError SketchEditor::Extend(int curveId, const Vec2& at) {
    return Edit([&]() -> EditError {
        const SketchCurve curve = CurveRef(curveId);
        if (curve.fixed) {
            return kProjected;
        }
        if (curve.kind != SketchCurveKind::Line && curve.kind != SketchCurveKind::Arc) {
            return "Extend works on lines and arcs";
        }
        const auto shape = Geometry(curveId);
        const bool atEnd = ParameterAt(shape, at) > 0.5;
        const std::size_t index = (curve.kind == SketchCurveKind::Arc ? 1 : 0) + (atEnd ? 1 : 0);
        const auto beyond = BeyondEnd(shape, atEnd);
        const auto reached = Crossings(beyond, curveId);
        if (reached.empty()) {
            return "There is no curve ahead to extend to";
        }
        // The rest of an arc starts at its end point, so its other end is reached from behind.
        const bool backwards = curve.kind == SketchCurveKind::Arc && !atEnd;
        const auto& target = backwards ? reached.back() : reached.front();
        CurveRef(curveId).points[index] = NewPointOn(PointAt(beyond, target.first), target.second);
        DropDangling({curve.points[index]});
        return {};
    });
}

EditError SketchEditor::Split(int curveId, const Vec2& at) {
    return Edit([&]() -> EditError {
        const SketchCurve curve = CurveRef(curveId);
        if (curve.fixed) {
            return kProjected;
        }
        if (curve.kind != SketchCurveKind::Line && curve.kind != SketchCurveKind::Arc) {
            return "Split works on lines and arcs";
        }
        const auto shape = Geometry(curveId);
        const double t = ParameterAt(shape, at);
        if (t <= kTolerance || t >= 1.0 - kTolerance) {
            return "Click between the ends of the curve";
        }
        const std::size_t end = curve.points.size() - 1;
        SketchCurve rest = curve;
        rest.points[end - 1] = AddPoint(PointAt(shape, t));
        const int middle = rest.points[end - 1];
        AddCurve(rest);
        CurveRef(curveId).points[end] = middle;
        return {};
    });
}

EditError SketchEditor::Offset(const std::vector<int>& curves, double distance) {
    return Edit([&]() -> EditError {
        if (curves.empty()) {
            return "Select the curves to offset first";
        }
        const auto chain = ChainOf(curves);
        if (!chain) {
            return "Offset works on lines, circles and arcs that are connected end to end";
        }
        std::vector<ProfileCurve> shapes;
        for (const int id : chain->curves) {
            shapes.push_back(Geometry(id));
        }
        double left = distance;
        if (chain->closed && SignedArea(shapes, chain->reversed) > 0.0) {
            left = -distance; // Outwards is on the right of a counter-clockwise loop.
        }
        const auto moved = OffsetChain(shapes, chain->reversed, chain->closed, left);
        if (!moved) {
            return "The offset is too large for this shape";
        }
        std::map<int, int> copies;
        for (std::size_t i = 0; i < chain->curves.size(); ++i) {
            const SketchCurve source = CurveRef(chain->curves[i]);
            SketchCurve copy = source;
            copy.fixed = false;
            copy.equation = {};
            copy.construction = source.construction && !source.fixed;
            copy.sourceBodyId.clear();
            copy.sourceEdgeId.clear();
            copy.radius = (*moved)[i].radius;
            for (std::size_t k = 0; k < copy.points.size(); ++k) {
                const bool center = IsRound(source) && k == 0;
                if (center) {
                    continue; // Offset circles and arcs share their center.
                }
                const auto [it, isNew] = copies.try_emplace(source.points[k], 0);
                if (isNew) {
                    it->second = AddPoint((*moved)[i].points[k]);
                }
                copy.points[k] = it->second;
            }
            AddCurve(copy);
        }
        return {};
    });
}

std::vector<std::pair<double, int>> SketchEditor::Crossings(const ProfileCurve& curve, int except) const {
    std::vector<std::pair<double, int>> out;
    for (const auto& other : data_.curves) {
        if (other.id == except) {
            continue;
        }
        auto shape = Geometry(other.id);
        if (IsDatumLine(other)) { // It has no ends. What is kept of it is only a short piece.
            constexpr double kLong = 1.0e5;
            const Vec2 a = shape.points[0];
            const Vec2 b = shape.points[1];
            shape.points = {{a.u - kLong * (b.u - a.u), a.v - kLong * (b.v - a.v)}, {b.u + kLong * (b.u - a.u), b.v + kLong * (b.v - a.v)}};
        }
        for (const auto& at : kernel::IntersectCurves(curve, shape)) {
            const double t = ParameterAt(curve, at);
            const bool atEnd = curve.kind != SketchCurveKind::Circle &&
                               (Distance(at, PointAt(curve, 0.0)) < kTolerance ||
                                Distance(at, PointAt(curve, 1.0)) < kTolerance);
            const bool known = std::any_of(out.begin(), out.end(), [&](const auto& c) {
                return Distance(PointAt(curve, c.first), at) < kTolerance;
            });
            if (!atEnd && !known) {
                out.emplace_back(t, other.id);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<SketchEditor::Chain> SketchEditor::ChainOf(const std::vector<int>& selected) const {
    const auto endsOf = [&](int id) {
        const auto& p = document::FindCurve(data_, id)->points;
        return std::pair(p[p.size() - 2], p[p.size() - 1]);
    };
    const auto isOpenCurve = [&](int id) {
        const auto kind = document::FindCurve(data_, id)->kind;
        return kind == SketchCurveKind::Line || kind == SketchCurveKind::Arc;
    };
    if (selected.size() == 1 && document::FindCurve(data_, selected[0])->kind == SketchCurveKind::Circle) {
        return Chain{selected, {false}, true};
    }
    if (!std::all_of(selected.begin(), selected.end(), isOpenCurve)) {
        return std::nullopt;
    }
    const auto touching = [&](int point, int except) {
        std::vector<int> out;
        for (const auto& c : data_.curves) {
            const bool allowed = selected.size() == 1
                                     ? c.construction == document::FindCurve(data_, selected[0])->construction
                                     : Contains(selected, c.id);
            if (c.id != except && allowed && isOpenCurve(c.id)) {
                const auto [a, b] = endsOf(c.id);
                if (a == point || b == point) {
                    out.push_back(c.id);
                }
            }
        }
        return out;
    };
    // Walk one way to the end of the chain or around the loop, then turn and collect.
    const auto walk = [&](int curve, bool reversed) {
        Chain chain{{curve}, {reversed}, false};
        const int origin = reversed ? endsOf(curve).second : endsOf(curve).first;
        for (;;) {
            const auto [a, b] = endsOf(chain.curves.back());
            const int end = chain.reversed.back() ? a : b;
            if (end == origin) {
                chain.closed = chain.curves.size() > 1;
                return chain;
            }
            const auto next = touching(end, chain.curves.back());
            if (next.size() != 1 || Contains(chain.curves, next[0])) {
                return chain;
            }
            chain.reversed.push_back(endsOf(next[0]).first != end);
            chain.curves.push_back(next[0]);
        }
    };
    Chain chain = walk(selected[0], false);
    if (!chain.closed) {
        chain = walk(chain.curves.back(), !chain.reversed.back());
        // Keep the direction in which the first selected curve was drawn.
        std::reverse(chain.curves.begin(), chain.curves.end());
        std::reverse(chain.reversed.begin(), chain.reversed.end());
        chain.reversed.flip();
    }
    if (selected.size() > 1 && chain.curves.size() != selected.size()) {
        return std::nullopt;
    }
    return chain;
}

int SketchEditor::NewPointOn(const Vec2& at, int curve) {
    // Reuse the end of the other curve when they meet there, so that the corner closes.
    for (const int id : document::FindCurve(data_, curve)->points) {
        const auto* point = document::FindPoint(data_, id);
        const bool center = IsRound(CurveRef(curve)) && id == CurveRef(curve).points[0];
        if (!center && Distance(point->at, at) < kTolerance) {
            return id;
        }
    }
    const int point = AddPoint(at);
    if (IsLine(CurveRef(curve)) || IsRound(CurveRef(curve))) {
        data_.constraints.push_back(
            {data_.nextId++, SketchConstraintKind::PointOnCurve, {point}, {curve}, 0.0, false});
    }
    return point;
}

} // namespace spark3d::sketch
