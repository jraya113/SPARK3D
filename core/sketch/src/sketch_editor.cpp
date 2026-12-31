#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_editor_parts.hpp"
#include "sketch_relations.hpp"
#include "sketch_solve.hpp"
#include "spark3d/document/sketch_sizes.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <utility>

namespace spark3d::sketch {

using namespace detail;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using document::SketchPoint;

namespace {

constexpr std::size_t kUndoLimit = 200;
constexpr const char* kHeld = "This point is fixed. Delete its Fix constraint to move it";

} // namespace

EditError SolveConstraints(SketchData& sketch) {
    const auto solved = SolveSketch(sketch);
    return solved.Ok() ? EditError() : solved.message.empty() ? "no solution was found" : solved.message;
}

SketchEditor::SketchEditor(SketchData sketch) : data_(std::move(sketch)) {
    status_ = SolveSketch(data_);
}

SketchEditor SketchEditor::Preview(SketchData sketch) {
    SketchEditor editor;
    editor.data_ = std::move(sketch);
    editor.preview_ = true;
    return editor;
}

const SketchFreedom& SketchEditor::Freedom() const {
    if (!freedom_) {
        freedom_ = FreedomOf(data_);
        if (!freedom_->isKnown && status_.Ok() && status_.dof == 0) {
            freedom_ = SketchFreedom{}; // The solver says it of the whole.
        }
    }
    return *freedom_;
}

int SketchEditor::WaysToMove() const {
    // The solver counts some constraints that repeat another one, as if each took a way to move away.
    return Freedom().isKnown ? Freedom().ways : status_.dof;
}

kernel::Result<double> SketchEditor::Evaluate(std::string_view formula) const {
    return document::EvaluateInSketch(data_, parameters_.value_or(document::ParameterTable{}), formula);
}

SolveResult SketchEditor::SolveWithFormulas(SketchData& sketch, const std::vector<int>& dragged, EditError& error) const {
    constexpr int kRounds = 20; // For formulas that use a size which is only measured
    const bool isLinked = parameters_ && document::HasLinkedSizes(sketch);
    bool changed = false;
    if (isLinked) {
        error = document::UpdateSizes(sketch, *parameters_, changed);
    }
    SolveResult solved = SolveSketch(sketch, dragged);
    for (int round = 0; isLinked && error.empty() && solved.Ok(); ++round) {
        changed = false;
        error = document::UpdateSizes(sketch, *parameters_, changed);
        if (!changed) {
            break;
        }
        if (round == kRounds) {
            error = "The dimensions keep changing each other. Use fewer driven dimensions in their formulas";
            break;
        }
        solved = SolveSketch(sketch, dragged);
    }
    return solved;
}

EditError SketchEditor::Edit(const std::function<EditError()>& edits) {
    if (depth_ > 0) {
        return edits(); // Part of the edit that is already running
    }
    const SketchData before = data_;
    ++depth_;
    EditError error = edits();
    --depth_;
    std::erase_if(data_.images, [&](const auto& image) { return !document::FindCurve(data_, image.line); });
    if (error.empty() && !preview_) {
        document::ReplaceMissingSizes(data_, before);
        const SolveResult solved = SolveWithFormulas(data_, {}, error);
        if (!error.empty()) {
            // A formula has no value.
        } else if (solved.Ok()) {
            status_ = solved;
        } else {
            error = solved.status == SolveStatus::TooManyUnknowns
                        ? "The sketch is too large for the constraint solver"
                        : "This does not fit the constraints of the sketch";
        }
    }
    if (!error.empty()) {
        refused_ = std::exchange(data_, before);
        return error;
    }
    refused_.reset();
    moving_ = false;
    freedom_.reset();
    undo_.push_back(before);
    if (undo_.size() > kUndoLimit) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
    return {};
}

void SketchEditor::Undo() {
    if (undo_.empty()) {
        return;
    }
    refused_.reset();
    moving_ = false;
    redo_.push_back(std::exchange(data_, std::move(undo_.back())));
    undo_.pop_back();
    status_ = SolveSketch(data_);
    freedom_.reset();
}

void SketchEditor::Redo() {
    if (redo_.empty()) {
        return;
    }
    refused_.reset();
    moving_ = false;
    undo_.push_back(std::exchange(data_, std::move(redo_.back())));
    redo_.pop_back();
    status_ = SolveSketch(data_);
    freedom_.reset();
}

// --- Drawing ---

int SketchEditor::AddPoint(const Vec2& at) {
    data_.points.push_back({data_.nextId, at, false});
    return data_.nextId++;
}

int SketchEditor::AddCurve(SketchCurve curve) {
    curve.id = data_.nextId++;
    data_.curves.push_back(std::move(curve));
    return data_.curves.back().id;
}

int SketchEditor::AddLine(int start, int end, bool construction) {
    return AddCurve({0, SketchCurveKind::Line, {start, end}, 0.0, construction, false, {}, {}});
}

int SketchEditor::AddCircle(int center, double radius, bool construction) {
    return AddCurve({0, SketchCurveKind::Circle, {center}, radius, construction, false, {}, {}});
}

int SketchEditor::AddArc(int center, int start, int end, bool construction) {
    return AddCurve({0, SketchCurveKind::Arc, {center, start, end}, 0.0, construction, false, {}, {}});
}

int SketchEditor::AddSpline(const std::vector<int>& through, bool construction) {
    return AddCurve({0, SketchCurveKind::Spline, through, 0.0, construction, false, {}, {}});
}

int SketchEditor::AddControlSpline(const std::vector<int>& controls, bool construction) {
    return AddCurve({0, SketchCurveKind::ControlSpline, controls, 0.0, construction, false, {}, {}});
}

// --- Changes ---

EditError SketchEditor::MovePoint(int point, const Vec2& to) {
    if (PointRef(point).fixed) {
        return kProjected;
    }
    if (IsHeld(point)) {
        return kHeld;
    }
    SketchData moved = data_;
    std::find_if(moved.points.begin(), moved.points.end(), [&](const auto& p) { return p.id == point; })->at = to;
    // The center of an arc or ellipse carries all of it, instead of changing its size.
    const Vec2 from = PointRef(point).at;
    for (const auto& c : data_.curves) {
        if ((c.kind == SketchCurveKind::Arc || c.kind == SketchCurveKind::Ellipse) && c.points[0] == point) {
            for (auto& p : moved.points) {
                if (!p.fixed && !IsHeld(p.id) && p.id != point && Contains(c.points, p.id)) {
                    p.at = {p.at.u + to.u - from.u, p.at.v + to.v - from.v};
                }
            }
        }
    }
    if (!moving_) {
        relations_ = keepRelations_ ? FindRelations(data_, point) : std::vector<SketchConstraint>{};
    }
    if (!relations_.empty()) {
        SketchData related = moved;
        related.constraints.insert(related.constraints.end(), relations_.begin(), relations_.end());
        const auto dragged = [&]() -> Vec2& { return std::find_if(related.points.begin(), related.points.end(), [&](const auto& p) { return p.id == point; })->at; };
        const bool isSolved = SolveSketch(related, {point}).Ok();
        // The solver only prefers to leave the point where it is, so with many relations it drifts a little.
        for (int again = 0; isSolved && again < 3 && std::hypot(dragged().u - to.u, dragged().v - to.v) > kTolerance; ++again) {
            const SketchData good = related;
            dragged() = to;
            if (!SolveSketch(related, {point}).Ok()) {
                related = good;
                break;
            }
        }
        if (isSolved) {
            related.constraints.resize(data_.constraints.size());
            moved = std::move(related);
        }
    }
    // Without the relations, for how far the sketch itself is defined
    EditError error;
    const auto solved = SolveWithFormulas(moved, {point}, error);
    if (!error.empty() || !solved.Ok()) {
        return "The constraints do not allow this move";
    }
    if (!moving_) {
        undo_.push_back(data_);
        redo_.clear();
        moving_ = true;
    }
    data_ = std::move(moved);
    status_ = solved;
    return {};
}

EditError SketchEditor::Remove(const SketchSelection& selection) {
    return Edit([&]() -> EditError {
        std::vector<int> loose = selection.points;
        std::vector<int> gone = selection.curves;
        for (const int point : selection.points) {
            const auto users = CurvesAt(point);
            gone.insert(gone.end(), users.begin(), users.end());
        }
        for (const auto& c : data_.curves) {
            if (Contains(gone, c.id)) {
                loose.insert(loose.end(), c.points.begin(), c.points.end());
            }
        }
        std::erase_if(data_.curves, [&](const auto& c) { return Contains(gone, c.id); });
        std::erase_if(data_.constraints, [&](const auto& c) { return Contains(selection.constraints, c.id); });
        std::erase_if(data_.texts, [&](const auto& t) { return Contains(selection.points, t.anchor); });
        DropDangling(loose);
        return {};
    });
}

EditError SketchEditor::ToggleConstruction(const std::vector<int>& curves) {
    return Edit([&]() -> EditError {
        for (const int id : curves) {
            auto& c = CurveRef(id);
            c.construction = !c.construction;
            c.centerline = false;
        }
        return {};
    });
}

EditError SketchEditor::ToggleCenterline(const std::vector<int>& curves) {
    return Edit([&]() -> EditError {
        for (const int id : curves) {
            auto& c = CurveRef(id);
            if (!IsLine(c)) {
                return "Only a line can be a centerline";
            }
            c.centerline = !c.centerline;
            c.construction = c.centerline || c.fixed;
        }
        return {};
    });
}

// --- Helpers ---

SketchPoint& SketchEditor::PointRef(int id) {
    return *std::find_if(data_.points.begin(), data_.points.end(), [&](const auto& p) { return p.id == id; });
}

SketchCurve& SketchEditor::CurveRef(int id) {
    return *std::find_if(data_.curves.begin(), data_.curves.end(), [&](const auto& c) { return c.id == id; });
}

ProfileCurve SketchEditor::Geometry(int curve) const {
    return document::GeometryOf(data_, *document::FindCurve(data_, curve));
}

std::vector<int> SketchEditor::CurvesAt(int point) const {
    std::vector<int> out;
    for (const auto& c : data_.curves) {
        if (Contains(c.points, point)) {
            out.push_back(c.id);
        }
    }
    return out;
}

bool SketchEditor::IsHeld(int point) const {
    return std::any_of(data_.constraints.begin(), data_.constraints.end(),
                       [&](const auto& c) { return c.kind == SketchConstraintKind::Fixed && Contains(c.points, point); });
}

bool SketchEditor::IsUsed(int point) const {
    return !CurvesAt(point).empty() || std::any_of(data_.texts.begin(), data_.texts.end(),
                                                   [&](const auto& t) { return t.anchor == point; });
}

std::vector<int> SketchEditor::PointsOf(const SketchSelection& selection) const {
    std::set<int> ids(selection.points.begin(), selection.points.end());
    for (const int id : selection.curves) {
        const auto& points = document::FindCurve(data_, id)->points;
        ids.insert(points.begin(), points.end());
    }
    return {ids.begin(), ids.end()};
}

void SketchEditor::DropDangling(const std::vector<int>& maybeUnused) {
    std::erase_if(data_.points, [&](const auto& p) { return Contains(maybeUnused, p.id) && !IsUsed(p.id); });
    std::erase_if(data_.constraints, [&](const SketchConstraint& c) {
        if (c.kind == SketchConstraintKind::PointOnCurve) {
            const auto* curve = document::FindCurve(data_, c.curves[0]);
            if (curve && Contains(curve->points, c.points[0])) {
                return true; // The point has become an end of the curve.
            }
        }
        return !std::all_of(c.points.begin(), c.points.end(),
                            [&](int id) { return document::FindPoint(data_, id) != nullptr; }) ||
               !std::all_of(c.curves.begin(), c.curves.end(),
                            [&](int id) { return document::FindCurve(data_, id) != nullptr; });
    });
}

} // namespace spark3d::sketch
