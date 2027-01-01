// What comes into a sketch from outside: equations, pictures, other curves and projected edges.
#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace spark3d::sketch {

using namespace detail;
using document::SketchCurve;

EditError SketchEditor::SetEquation(int curve, const document::CurveEquation& equation, const std::vector<Vec2>& places,
                                    bool construction) {
    if (places.size() < 2) {
        return "The equation gives no curve";
    }
    return Edit([&]() -> EditError {
        int id = curve;
        if (id == 0) {
            SketchCurve added{0, SketchCurveKind::Spline, {AddPoint(places.front()), AddPoint(places.back())}, 0.0, construction, true, {}, {}};
            for (const int end : added.points) {
                PointRef(end).fixed = true;
            }
            id = AddCurve(std::move(added));
        }
        document::SetCurvePlaces(data_, id, places);
        CurveRef(id).equation = equation;
        return {};
    });
}

EditError SketchEditor::SetImage(document::SketchImage image, const Vec2& at, double width) {
    return Edit([&]() -> EditError {
        const auto found = std::find_if(data_.images.begin(), data_.images.end(), [&](const auto& i) { return i.id == image.id; });
        if (found != data_.images.end()) {
            image.line = found->line;
            *found = std::move(image);
            return {};
        }
        if (!image.data || !(image.aspect > 0.0) || !(width > kTolerance)) {
            return "This picture cannot be shown";
        }
        const int start = AddPoint(at);
        image.line = AddLine(start, AddPoint({at.u + width, at.v}), true);
        image.id = data_.nextId++;
        data_.images.push_back(std::move(image));
        return {};
    });
}

EditError SketchEditor::Insert(const std::vector<ProfileCurve>& curves, const std::vector<Vec2>& points, bool construction,
                               bool* fixed) {
    constexpr double kMeets = 1.0e-3;
    constexpr std::size_t kMostRound = 800; // Each circle and arc is work for the solver.
    const auto isRound = [](const ProfileCurve& c) { return c.kind == SketchCurveKind::Arc || c.kind == SketchCurveKind::Circle; };
    const bool holds = static_cast<std::size_t>(std::count_if(curves.begin(), curves.end(), isRound)) > kMostRound;
    if (fixed) {
        *fixed = holds;
    }
    return Edit([&]() -> EditError {
        // Points by the cell of a grid that they lie in, so that large drawings are quick.
        std::multimap<std::pair<long long, long long>, int> cells;
        std::map<int, Vec2> places;
        const auto cellOf = [](double value) { return static_cast<long long>(std::floor(value / kMeets)); };
        const auto pointAt = [&](const Vec2& at, bool shares) {
            for (long long i = cellOf(at.u) - 1; shares && i <= cellOf(at.u) + 1; ++i) {
                for (long long k = cellOf(at.v) - 1; k <= cellOf(at.v) + 1; ++k) {
                    const auto [first, last] = cells.equal_range({i, k});
                    for (auto it = first; it != last; ++it) {
                        if (Distance(places.at(it->second), at) < kMeets) {
                            return it->second;
                        }
                    }
                }
            }
            const int id = AddPoint(at);
            data_.points.back().fixed = holds;
            if (shares) {
                cells.emplace(std::pair(cellOf(at.u), cellOf(at.v)), id);
                places[id] = at;
            }
            return id;
        };
        std::set<std::vector<int>> known; // Drawings often hold the same line twice.
        std::size_t added = 0;
        for (const auto& c : curves) {
            SketchCurve curve;
            curve.kind = c.kind;
            curve.radius = c.radius;
            curve.construction = construction;
            curve.fixed = holds;
            const bool hasCenter = isRound(c) || c.kind == SketchCurveKind::Ellipse;
            const bool isSpline = c.kind == SketchCurveKind::Spline || c.kind == SketchCurveKind::ControlSpline;
            const std::size_t count = c.points.size();
            if (count < (c.kind == SketchCurveKind::Circle ? 1U : c.kind == SketchCurveKind::Arc ? 3U : 2U)) {
                continue;
            }
            const std::size_t start = hasCenter ? 1 : 0;
            const bool isTiny = (c.kind == SketchCurveKind::Line || c.kind == SketchCurveKind::Arc) && Distance(c.points[start], c.points[start + 1]) < kMeets;
            if (isTiny || (c.kind == SketchCurveKind::Circle && c.radius < kMeets)) {
                continue;
            }
            for (std::size_t i = 0; i < count; ++i) {
                const bool isInside = isSpline && i > 0 && i + 1 < count;
                curve.points.push_back(pointAt(c.points[i], !isInside));
            }
            std::vector<int> key = curve.points;
            if (c.kind == SketchCurveKind::Line) {
                std::sort(key.begin(), key.end());
            }
            key.push_back(static_cast<int>(c.kind));
            key.push_back(static_cast<int>(std::lround(c.radius / kMeets) % 1000000000));
            if (!known.insert(std::move(key)).second) {
                continue;
            }
            AddCurve(std::move(curve));
            ++added;
        }
        for (const auto& at : points) {
            pointAt(at, true);
        }
        return added == 0 && points.empty() ? "There is nothing to draw in this file" : "";
    });
}

EditError SketchEditor::Project(const ProjectedEdge2D& edge) {
    if (!edge.valid) {
        return "This edge cannot be projected";
    }
    return Edit([&]() -> EditError {
        SketchCurve curve;
        curve.fixed = true;
        curve.construction = true;
        curve.sourceBodyId = edge.bodyId;
        curve.sourceEdgeId = edge.edgeId;
        std::vector<Vec2> places;
        switch (edge.kind) {
        case ProjectedCurveKind::Line:
            places = {edge.start, edge.end};
            break;
        case ProjectedCurveKind::Arc:
            curve.kind = SketchCurveKind::Arc;
            places = {edge.center, edge.start, edge.end};
            break;
        case ProjectedCurveKind::Circle:
            curve.kind = SketchCurveKind::Circle;
            curve.radius = edge.radius;
            places = {edge.center};
            break;
        case ProjectedCurveKind::Polyline:
            curve.kind = SketchCurveKind::Spline;
            places = edge.points;
            break;
        case ProjectedCurveKind::Point:
            return "This edge points straight at the sketch. Project an edge that crosses it";
        }
        for (auto& existing : data_.curves) {
            if (edge.edgeId.empty() || existing.sourceBodyId != edge.bodyId || existing.sourceEdgeId != edge.edgeId) {
                continue;
            }
            if (existing.kind != curve.kind || existing.points.size() != places.size()) {
                return "The edge changed its shape. Delete its projection and project it again";
            }
            existing.radius = curve.radius;
            for (std::size_t i = 0; i < places.size(); ++i) {
                PointRef(existing.points[i]).at = places[i];
            }
            return {};
        }
        std::set<int> onEquations; // Those move when a parameter changes, and lines of planes with their plane.
        for (const auto& c : data_.curves) {
            if (!c.equation.Empty() || IsDatumLine(c)) {
                onEquations.insert(c.points.begin(), c.points.end());
            }
        }
        for (const auto& at : places) {
            // Neighboring edges share their corner, and lines that end there join both.
            const auto shared = std::find_if(data_.points.begin(), data_.points.end(), [&](const auto& p) {
                return p.fixed && p.source.empty() && !onEquations.contains(p.id) && Distance(p.at, at) < kTolerance;
            });
            if (shared != data_.points.end()) {
                curve.points.push_back(shared->id);
                continue;
            }
            curve.points.push_back(AddPoint(at));
            data_.points.back().fixed = true;
        }
        AddCurve(std::move(curve));
        return {};
    });
}

} // namespace spark3d::sketch
