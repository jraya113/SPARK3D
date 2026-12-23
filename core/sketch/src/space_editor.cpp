#include "spark3d/sketch/space_editor.hpp"

#include "spark3d/sketch/space_solver.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::sketch {

using document::SpaceCurveKind;
using document::SpaceRule;
using document::SpaceSketch;

SpaceEditor::Error SpaceEditor::Change(const std::function<Error(State&)>& change, const std::vector<int>& dragged) {
    constexpr std::size_t kMostSteps = 200;
    State state{sketch_, last_, spline_};
    if (auto error = change(state); !error.empty()) {
        return error;
    }
    if (auto error = SolveSpaceConstraints(state.sketch, dragged); !error.empty()) {
        return error;
    }
    before_.push_back({std::move(sketch_), last_, spline_});
    if (before_.size() > kMostSteps) {
        before_.erase(before_.begin());
    }
    sketch_ = std::move(state.sketch);
    last_ = state.last;
    spline_ = state.spline;
    return {};
}

SpaceEditor::Error SpaceEditor::Extend(State& state, SpaceCurveKind kind, int point) {
    auto& s = state.sketch;
    if (state.last == point) {
        return "Click another place for the next point";
    }
    const int from = std::exchange(state.last, point);
    if (from == 0) {
        return {};
    }
    if (kind == SpaceCurveKind::Line) {
        s.curves.push_back({s.nextId++, kind, {from, point}});
        state.spline = 0;
        return {};
    }
    const auto spline = std::find_if(s.curves.begin(), s.curves.end(), [&](const auto& c) { return c.id == state.spline; });
    if (spline == s.curves.end()) {
        state.spline = s.nextId;
        s.curves.push_back({s.nextId++, kind, {from, point}});
        return {};
    }
    auto& points = spline->points;
    if (point == points.front() && points.size() > 2) {
        points.push_back(point);
        state.last = state.spline = 0;
        return {};
    }
    if (std::find(points.begin(), points.end(), point) != points.end()) {
        return "A spline can only come back to its first point, after at least two others";
    }
    points.push_back(point);
    return {};
}

SpaceEditor::Error SpaceEditor::DrawTo(SpaceCurveKind kind, const kernel::Vec3& at, const std::optional<document::EdgeAnchor>& anchor) {
    return Change([&](State& state) {
        const int id = state.sketch.nextId++;
        state.sketch.points.push_back({id, at, false, anchor});
        return Extend(state, kind, id);
    });
}

SpaceEditor::Error SpaceEditor::DrawToPoint(SpaceCurveKind kind, int point) {
    return Change([&](State& state) { return Extend(state, kind, point); });
}

void SpaceEditor::EndLine() noexcept {
    last_ = spline_ = 0;
}

SpaceEditor::Error SpaceEditor::MovePoint(int point, const kernel::Vec3& to) {
    return Change([&](State& state) -> Error {
        auto* p = document::FindPoint(state.sketch, point);
        if (!p) {
            return "Select a point";
        }
        p->at = to;
        p->anchor.reset(); // The user puts it somewhere else.
        return {};
    }, {point});
}

SpaceEditor::Error SpaceEditor::SetFixed(int point, bool fixed) {
    return Change([&](State& state) -> Error {
        auto* p = document::FindPoint(state.sketch, point);
        if (p) {
            p->fixed = fixed;
        }
        return p ? Error() : "Select a point";
    });
}

SpaceEditor::Error SpaceEditor::SetBend(int point, double radius) {
    return Change([&](State& state) -> Error {
        auto* p = document::FindPoint(state.sketch, point);
        if (!p || (radius > 0.0 && !IsCorner(point))) {
            return "Select a point where two straight lines meet";
        }
        p->bend = radius;
        return {};
    });
}

SpaceEditor::Error SpaceEditor::SetConstruction(const std::vector<int>& curves, bool construction) {
    return Change([&](State& state) -> Error {
        for (auto& c : state.sketch.curves) {
            if (std::find(curves.begin(), curves.end(), c.id) != curves.end()) {
                c.construction = construction;
            }
        }
        return {};
    });
}

SpaceEditor::Error SpaceEditor::AddConstraint(SpaceRule rule, const std::vector<int>& curves, double size, const std::string& formula) {
    const bool needsTwo = document::NeedsTwoCurves(rule);
    if (curves.size() < (needsTwo ? 2U : 1U)) {
        return needsTwo ? "Select two lines" : "Select a line";
    }
    return Change([&](State& state) -> Error {
        auto& s = state.sketch;
        // The first line is the one that the others are to be like. A rule about one line goes to each.
        for (std::size_t i = needsTwo ? 1 : 0; i < curves.size(); ++i) {
            document::SpaceConstraint c{s.nextId++, rule, needsTwo ? curves[0] : curves[i], needsTwo ? curves[i] : 0, size, formula};
            const auto* first = document::FindCurve(s, c.a);
            if (rule == SpaceRule::Tangent && first && first->kind == SpaceCurveKind::Line) {
                std::swap(c.a, c.b);
            }
            const bool isThere = std::any_of(s.constraints.begin(), s.constraints.end(), [&](const auto& other) {
                return other.rule == rule && ((other.a == c.a && other.b == c.b) || (other.a == c.b && other.b == c.a));
            });
            if (isThere) {
                return "These lines have this constraint already";
            }
            const auto* a = document::FindCurve(s, c.a);
            const auto* b = document::FindCurve(s, c.b);
            if (HasSize(rule) && size == 0.0 && a && (b || !needsTwo)) {
                c.value = MeasuredSize(s, c);
            }
            s.constraints.push_back(std::move(c));
        }
        return {};
    });
}

SpaceEditor::Error SpaceEditor::SetSize(int constraint, double size, const std::string& formula) {
    return Change([&](State& state) -> Error {
        for (auto& c : state.sketch.constraints) {
            if (c.id == constraint && document::HasSize(c.rule)) {
                c.value = size;
                c.formula = formula;
                return {};
            }
        }
        return "Select a length or an angle";
    });
}

SpaceEditor::Error SpaceEditor::Delete(const std::vector<int>& ids) {
    return Change([&](State& state) -> Error {
        document::Remove(state.sketch, ids);
        if (!document::FindPoint(state.sketch, state.last) || !document::FindCurve(state.sketch, state.spline)) {
            state.last = document::FindPoint(state.sketch, state.last) ? state.last : 0;
            state.spline = 0;
        }
        return {};
    });
}

void SpaceEditor::Undo() {
    if (!before_.empty()) {
        sketch_ = std::move(before_.back().sketch);
        last_ = before_.back().last;
        spline_ = before_.back().spline;
        before_.pop_back();
    }
}

void SpaceEditor::JoinSteps() {
    if (before_.size() > 1) {
        before_.pop_back();
    }
}

bool SpaceEditor::IsCorner(int point) const {
    const auto lines = std::count_if(sketch_.curves.begin(), sketch_.curves.end(), [&](const auto& c) {
        return !c.construction && c.kind == SpaceCurveKind::Line && (c.points[0] == point || c.points[1] == point);
    });
    const bool onSpline = std::any_of(sketch_.curves.begin(), sketch_.curves.end(), [&](const auto& c) {
        return c.kind == SpaceCurveKind::Spline && std::find(c.points.begin(), c.points.end(), point) != c.points.end();
    });
    return lines == 2 && !onSpline;
}

} // namespace spark3d::sketch
