#include "spark3d/sketch/sketch_editor.hpp"

#include "spark3d/document/sketch_sizes.hpp"

#include "sketch_geometry.hpp"
#include "sketch_relations.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::sketch {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using document::SketchPoint;

namespace {

constexpr double kTolerance = 1.0e-6;
constexpr std::size_t kUndoLimit = 200;
constexpr const char* kOnlyPoints = "Splines and ellipses cannot be constrained. Constrain their points instead";
constexpr const char* kProjected = "Projected edges, curves from equations and the origin stay where they are";
constexpr const char* kHeld = "This point is fixed. Delete its Fix constraint to move it";

bool IsRound(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc;
}
bool IsLine(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Line;
}

Vec2 Apply(const SketchTransform& t, const Vec2& p) {
    const double angle = t.angleDegrees * std::numbers::pi / 180.0;
    const double u = (p.u - t.center.u) * t.scale;
    const double v = (p.v - t.center.v) * t.scale;
    return {t.center.u + u * std::cos(angle) - v * std::sin(angle) + t.shift.u,
            t.center.v + u * std::sin(angle) + v * std::cos(angle) + t.shift.v};
}

/// The text without its anchor turned and scaled.
document::SketchText Moved(document::SketchText text, const SketchTransform& t) {
    text.angleDegrees = std::remainder(text.angleDegrees + t.angleDegrees, 360.0);
    text.height *= t.scale;
    for (auto& curve : text.outlines) {
        for (auto& p : curve.points) {
            p = {p.u * t.scale, p.v * t.scale};
        }
    }
    return text;
}

/// Whether the constraint would still hold for geometry that is moved as a whole.
bool Survives(const SketchConstraint& c, const SketchTransform& t) {
    const bool turned = std::abs(std::remainder(t.angleDegrees, 360.0)) > 1.0e-9;
    const bool scaled = std::abs(t.scale - 1.0) > 1.0e-12;
    switch (c.kind) {
    case SketchConstraintKind::Horizontal:
    case SketchConstraintKind::Vertical:
        return !turned;
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance:
        return !turned && !scaled;
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::LineDiameter:
        return !scaled;
    default:
        return true;
    }
}

bool Contains(const std::vector<int>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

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
        std::set<int> onEquations; // Those move when a parameter changes.
        for (const auto& c : data_.curves) {
            if (!c.equation.Empty()) {
                onEquations.insert(c.points.begin(), c.points.end());
            }
        }
        for (const auto& at : places) {
            // Neighboring edges share their corner, and lines that end there join both.
            const auto shared = std::find_if(data_.points.begin(), data_.points.end(), [&](const auto& p) {
                return p.fixed && !onEquations.contains(p.id) && Distance(p.at, at) < kTolerance;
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

// --- Constraints ---

EditError SketchEditor::Constrain(SketchConstraint constraint) {
    return Edit([&]() -> EditError {
        for (const int id : constraint.curves) {
            const auto* curve = document::FindCurve(data_, id);
            if (curve && !IsLine(*curve) && !IsRound(*curve)) {
                return kOnlyPoints;
            }
        }
        SketchData trial = data_;
        const auto without = SolveSketch(trial);
        constraint.id = data_.nextId++;
        data_.constraints.push_back(constraint);
        const auto with = SolveSketch(data_);
        if (!with.Ok()) {
            return "This contradicts the other constraints, or there is no shape that fits";
        }
        if (with.status == SolveStatus::RedundantOkay && without.status != SolveStatus::RedundantOkay) {
            return "The other constraints already ensure this";
        }
        return {};
    });
}

bool SketchEditor::TryConstrain(SketchConstraint constraint) {
    if (preview_) {
        return false;
    }
    const SketchData before = data_;
    if (Constrain(std::move(constraint)).empty()) {
        return true;
    }
    data_ = before;
    return false;
}

void SketchEditor::TryConstrainAll(const std::vector<SketchConstraint>& wanted) {
    if (preview_) {
        return;
    }
    // The solver does not notice every constraint that is there twice, and then counts too few ways to move.
    const auto isThere = [this](const SketchConstraint& c) {
        return std::any_of(data_.constraints.begin(), data_.constraints.end(), [&](const SketchConstraint& each) {
            return each.kind == c.kind && !each.driven && !IsDimension(c.kind) &&
                   std::is_permutation(each.points.begin(), each.points.end(), c.points.begin(), c.points.end()) &&
                   std::is_permutation(each.curves.begin(), each.curves.end(), c.curves.begin(), c.curves.end());
        });
    };
    std::vector<SketchConstraint> constraints;
    std::copy_if(wanted.begin(), wanted.end(), std::back_inserter(constraints), [&](const auto& c) { return !isThere(c); });
    if (constraints.empty()) {
        return;
    }
    // Mostly all of them fit, and then solving once is enough.
    SketchData trial = data_;
    const bool wasRedundant = SolveSketch(trial).status == SolveStatus::RedundantOkay;
    trial = data_;
    for (SketchConstraint c : constraints) {
        c.id = trial.nextId++;
        trial.constraints.push_back(std::move(c));
    }
    const auto solved = SolveSketch(trial);
    if (solved.Ok() && !wasRedundant && solved.status != SolveStatus::RedundantOkay) {
        data_ = std::move(trial);
        return;
    }
    for (const auto& c : constraints) {
        TryConstrain(c);
    }
}

EditError SketchEditor::ConstrainSelection(SketchConstraintKind kind, const SketchSelection& selection) {
    std::vector<int> lines;
    std::vector<int> round;
    for (const int id : selection.curves) {
        const auto* curve = document::FindCurve(data_, id);
        if (curve && IsLine(*curve)) {
            lines.push_back(id);
        } else if (curve && IsRound(*curve)) {
            round.push_back(id);
        } else {
            return kOnlyPoints;
        }
    }
    const auto& points = selection.points;
    const std::size_t curveCount = selection.curves.size();
    SketchConstraint c;
    c.kind = kind;
    c.curves = selection.curves;
    c.points = points;
    switch (kind) {
    case SketchConstraintKind::Coincident:
        if (points.size() == 1 && curveCount == 1) {
            c.kind = SketchConstraintKind::PointOnCurve;
            return Constrain(c);
        }
        return points.size() == 2 && curveCount == 0 ? Constrain(c)
                                                     : "Select two points, or a point and a curve";
    case SketchConstraintKind::Horizontal:
    case SketchConstraintKind::Vertical:
        if (points.size() == 2 && curveCount == 0) {
            return Constrain(c);
        }
        if (lines.empty() || !points.empty() || !round.empty()) {
            return "Select one or more lines, or two points";
        }
        return Edit([&]() -> EditError {
            for (const int line : lines) {
                c.curves = {line};
                if (auto error = Constrain(c); !error.empty()) {
                    return error;
                }
            }
            return {};
        });
    case SketchConstraintKind::Parallel:
    case SketchConstraintKind::Perpendicular:
        return lines.size() == 2 && round.empty() && points.empty() ? Constrain(c) : "Select two lines";
    case SketchConstraintKind::Tangent:
        return curveCount == 2 && !round.empty() && points.empty()
                   ? Constrain(c)
                   : "Select a circle or an arc, and a line or another circle or arc";
    case SketchConstraintKind::Concentric:
        return round.size() == 2 && lines.empty() && points.empty() ? Constrain(c)
                                                                    : "Select two circles or arcs";
    case SketchConstraintKind::Equal:
        return points.empty() && curveCount == 2 && (lines.size() == 2 || round.size() == 2)
                   ? Constrain(c)
                   : "Select two lines, or two circles or arcs";
    case SketchConstraintKind::Symmetric: {
        const char* request = "Select two points, lines or circles, and then the line between them";
        if (lines.empty()) {
            return request;
        }
        const int axis = selection.curves.back();
        if (!Contains(lines, axis)) {
            return request;
        }
        const auto mirrorPair = [&](int a, int b) {
            return Constrain({0, SketchConstraintKind::Symmetric, {a, b}, {axis}, 0.0, false});
        };
        if (points.size() == 2 && curveCount == 1) {
            return mirrorPair(points[0], points[1]);
        }
        if (!points.empty() || curveCount != 3) {
            return request;
        }
        const SketchCurve a = CurveRef(selection.curves[0]);
        const SketchCurve b = CurveRef(selection.curves[1]);
        if (a.kind != b.kind || a.kind == SketchCurveKind::Arc) {
            return request;
        }
        return Edit([&]() -> EditError {
            if (a.kind == SketchCurveKind::Circle) {
                auto error = mirrorPair(a.points[0], b.points[0]);
                return error.empty()
                           ? Constrain({0, SketchConstraintKind::Equal, {}, {a.id, b.id}, 0.0, false})
                           : error;
            }
            // Pair the ends that already lie across from each other.
            const auto mid = Geometry(axis);
            const auto across = [&](int point) {
                const Vec2 at = PointRef(point).at;
                const Vec2 foot = PointAt(mid, ParameterAt(mid, at));
                return Vec2{2.0 * foot.u - at.u, 2.0 * foot.v - at.v};
            };
            const Vec2 start = across(a.points[0]);
            const bool swapped = Distance(start, PointRef(b.points[1]).at) <
                                 Distance(start, PointRef(b.points[0]).at);
            for (std::size_t i = 0; i < 2; ++i) {
                const int other = b.points[swapped ? 1 - i : i];
                if (other == a.points[i]) {
                    // The lines share this corner, so it can only lie on the mirror line.
                    if (!TryConstrain({0, SketchConstraintKind::PointOnCurve, {other}, {axis}, 0.0, false}) &&
                        Distance(across(other), PointRef(other).at) > kTolerance) {
                        return "The corner between the lines cannot move onto the mirror line";
                    }
                } else if (auto error = mirrorPair(a.points[i], other); !error.empty()) {
                    return error;
                }
            }
            return {};
        });
    }
    case SketchConstraintKind::Midpoint:
        return points.size() == 1 && curveCount == 1 && lines.size() == 1 ? Constrain(c) : "Select a point and a line";
    case SketchConstraintKind::Fixed:
        if (selection.Empty()) {
            return "Select what to fix first";
        }
        return Edit([&]() -> EditError {
            bool isNew = false;
            for (const int id : PointsOf(selection)) {
                isNew |= !PointRef(id).fixed && TryConstrain({0, kind, {id}, {}, 0.0, false});
            }
            for (const int id : round) {
                isNew |= CurveRef(id).kind == SketchCurveKind::Circle && TryConstrain({0, kind, {}, {id}, 0.0, false});
            }
            return isNew ? "" : "This cannot move already";
        });
    case SketchConstraintKind::PointOnCurve:
    case SketchConstraintKind::Distance:
    case SketchConstraintKind::HorizontalDistance:
    case SketchConstraintKind::VerticalDistance:
    case SketchConstraintKind::PointLineDistance:
    case SketchConstraintKind::Angle:
    case SketchConstraintKind::Diameter:
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::LineDiameter:
        break;
    }
    return "Use Dimension for sizes";
}

EditError SketchEditor::MakeCollinear(const SketchSelection& selection) {
    const auto isLine = [&](int id) { return IsLine(CurveRef(id)); };
    if (!selection.points.empty() || selection.curves.size() < 2 ||
        !std::all_of(selection.curves.begin(), selection.curves.end(), isLine)) {
        return "Select two or more lines";
    }
    return Edit([&]() -> EditError {
        const int first = selection.curves.front();
        bool isNew = false;
        for (std::size_t i = 1; i < selection.curves.size(); ++i) {
            for (const int point : std::vector<int>(CurveRef(selection.curves[i]).points)) {
                if (Contains(CurveRef(first).points, point)) {
                    continue; // The corner that both share
                }
                const SketchConstraint onLine{0, SketchConstraintKind::PointOnCurve, {point}, {first}, 0.0, false};
                if (TryConstrain(onLine)) {
                    isNew = true;
                } else if (const auto line = Geometry(first); Distance(PointAt(line, ParameterAt(line, PointRef(point).at)),
                                                                        PointRef(point).at) > kTolerance) {
                    return "This contradicts the other constraints";
                }
            }
        }
        return isNew ? "" : "The other constraints already ensure this";
    });
}

std::vector<Vec2> SketchEditor::OpenEnds() const {
    constexpr double kMeets = 1.0e-4;
    std::vector<ProfileCurve> shapes;
    for (const auto& curve : data_.curves) {
        if (!curve.construction && !curve.centerline) {
            shapes.push_back(Geometry(curve.id));
        }
    }
    std::vector<Vec2> open;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        const auto& shape = shapes[i];
        if (shape.kind == SketchCurveKind::Circle || shape.kind == SketchCurveKind::Ellipse) {
            continue;
        }
        const Vec2 start = shape.points[shape.kind == SketchCurveKind::Arc ? 1 : 0];
        const Vec2 end = shape.points.back();
        if (Distance(start, end) < kMeets) {
            continue; // A closed spline
        }
        for (const Vec2& at : {start, end}) {
            bool meets = false;
            for (std::size_t k = 0; k < shapes.size() && !meets; ++k) {
                meets = k != i && DistanceTo(shapes[k], at) < kMeets;
            }
            if (!meets) {
                open.push_back(at);
            }
        }
    }
    return open;
}

std::optional<SketchEditor::Dimension> SketchEditor::DimensionOf(const SketchSelection& selection) const {
    std::vector<const SketchCurve*> curves;
    std::vector<int> points = selection.points;
    const bool isPair = selection.points.size() + selection.curves.size() == 2;
    for (const int id : selection.curves) {
        const auto* curve = document::FindCurve(data_, id);
        if (isPair && IsRound(*curve)) {
            points.push_back(curve->points[0]); // Distances to a circle are measured from its center.
        } else {
            curves.push_back(curve);
        }
    }
    if (points.size() == 2 && points[0] == points[1]) {
        return std::nullopt;
    }
    const auto at = [&](int id) { return document::FindPoint(data_, id)->at; };
    if (points.empty() && curves.size() == 1 && IsRound(*curves[0])) {
        const auto shape = Geometry(curves[0]->id);
        const double radius = curves[0]->kind == SketchCurveKind::Circle
                                  ? shape.radius
                                  : Distance(shape.points[0], shape.points[1]);
        if (curves[0]->kind == SketchCurveKind::Arc) {
            return Dimension{{0, SketchConstraintKind::Radius, {}, {curves[0]->id}, radius, false}, "Radius"};
        }
        return Dimension{{0, SketchConstraintKind::Diameter, {}, {curves[0]->id}, 2.0 * radius, false},
                         "Diameter"};
    }
    if (points.empty() && curves.size() == 1 && IsLine(*curves[0])) {
        const auto& ends = curves[0]->points;
        return Dimension{{0, SketchConstraintKind::Distance, ends, {}, Distance(at(ends[0]), at(ends[1])), false},
                         "Length"};
    }
    if (points.size() == 2 && curves.empty()) {
        return Dimension{
            {0, SketchConstraintKind::Distance, points, {}, Distance(at(points[0]), at(points[1])), false},
            "Distance"};
    }
    const auto toLine = [&](int point, int line) {
        const auto shape = Geometry(line);
        if (document::FindCurve(data_, line)->centerline) { // A part that is turned has its diameter there.
            return Dimension{{0, SketchConstraintKind::LineDiameter, {point}, {line},
                              2.0 * Distance(at(point), PointAt(shape, ParameterAt(shape, at(point)))), false},
                             "Diameter"};
        }
        return Dimension{{0, SketchConstraintKind::PointLineDistance, {point}, {line},
                          Distance(at(point), PointAt(shape, ParameterAt(shape, at(point)))), false},
                         "Distance"};
    };
    if (points.size() == 1 && curves.size() == 1 && IsLine(*curves[0])) {
        return toLine(points[0], curves[0]->id);
    }
    if (points.empty() && curves.size() == 2 && IsLine(*curves[0]) && IsLine(*curves[1])) {
        const int a = curves[0]->id;
        const int b = curves[1]->id;
        const double straight = MeasuredAngle(data_, a, b, false);
        if (straight < 0.5 || straight > 179.5) { // Meant to be parallel
            return curves[0]->centerline && !curves[1]->centerline ? toLine(curves[1]->points[0], a) : toLine(curves[0]->points[0], b);
        }
        // Measure the corner itself when the lines meet, and the smaller angle otherwise.
        const auto& p = curves[0]->points;
        const auto& q = curves[1]->points;
        bool flipped = straight > 90.0;
        if (p[0] == q[0] || p[1] == q[1]) {
            flipped = false;
        } else if (p[0] == q[1] || p[1] == q[0]) {
            flipped = true;
        }
        return Dimension{
            {0, SketchConstraintKind::Angle, {}, {a, b}, MeasuredAngle(data_, a, b, flipped), flipped}, "Angle"};
    }
    return std::nullopt;
}

EditError SketchEditor::SetDimension(int constraintId, double value, const std::string& formula) {
    return Edit([&]() -> EditError {
        for (auto& c : data_.constraints) {
            if (c.id == constraintId) {
                if (c.driven) {
                    return "This dimension is driven: the other constraints set its size";
                }
                c.value = value;
                c.formula = formula;
                return {};
            }
        }
        return "This dimension no longer exists";
    });
}

int SketchEditor::AddDimension(SketchConstraint dimension) {
    const int id = data_.nextId; // Constrain gives it this one.
    if (Constrain(dimension).empty()) {
        return id;
    }
    dimension.driven = true;
    dimension.formula.clear();
    return Constrain(dimension).empty() ? id : 0;
}

EditError SketchEditor::ToggleDriven(const std::vector<int>& constraints) {
    return Edit([&]() -> EditError {
        bool found = false;
        for (auto& c : data_.constraints) {
            if (!Contains(constraints, c.id) || !document::IsDimension(c.kind)) {
                continue;
            }
            found = true;
            c.driven = !c.driven;
            c.formula.clear();
            SketchData trial = data_;
            if (!c.driven && SolveSketch(trial).status != SolveStatus::Okay) {
                return "The other constraints already set this size";
            }
        }
        return found ? EditError() : "Select a dimension first";
    });
}

void SketchEditor::PlaceDimension(int constraintId, const Vec2& place) {
    for (auto& c : data_.constraints) {
        if (c.id == constraintId) {
            if (!moving_) {
                undo_.push_back(data_);
                redo_.clear();
                moving_ = true;
            }
            c.placed = true;
            c.place = place;
            return;
        }
    }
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

EditError SketchEditor::Transform(
    const SketchSelection& selection, const SketchTransform& transform, bool copy) {
    if (transform.scale <= 0.0) {
        return "The scale must be positive";
    }
    if (copy) {
        return Edit([&] { return Copy(selection, transform); });
    }
    return Edit([&]() -> EditError {
        const auto moving = PointsOf(selection);
        if (moving.empty()) {
            return "Select what to move first";
        }
        for (const int id : moving) {
            if (PointRef(id).fixed) {
                return kProjected;
            }
        }
        std::erase_if(data_.constraints, [&](const SketchConstraint& c) {
            const bool inside =
                std::all_of(c.points.begin(), c.points.end(), [&](int id) { return Contains(moving, id); }) &&
                std::all_of(c.curves.begin(), c.curves.end(),
                            [&](int id) { return Contains(selection.curves, id); });
            return inside && !Survives(c, transform);
        });
        std::map<int, Vec2> wanted;
        for (const int id : moving) {
            wanted[id] = PointRef(id).at = Apply(transform, PointRef(id).at);
        }
        for (const int id : selection.curves) {
            CurveRef(id).radius *= transform.scale;
        }
        for (auto& text : data_.texts) {
            if (Contains(moving, text.anchor)) {
                text = Moved(text, transform);
            }
        }
        if (!SolveSketch(data_, moving).Ok() ||
            std::any_of(wanted.begin(), wanted.end(), [&](const auto& entry) {
                return Distance(PointRef(entry.first).at, entry.second) > 1.0e-3;
            })) {
            return "The constraints hold this in place. Remove some of them first";
        }
        return {};
    });
}

EditError SketchEditor::Copy(const SketchSelection& selection, const SketchTransform& transform) {
    const auto sources = PointsOf(selection);
    if (sources.empty()) {
        return "Select what to copy first";
    }
    std::map<int, int> ids;
    for (const int id : sources) {
        const int copy = AddPoint(Apply(transform, PointRef(id).at));
        ids[id] = copy;
    }
    for (const int id : selection.curves) {
        SketchCurve copy = CurveRef(id);
        copy.construction = copy.construction && !copy.fixed;
        copy.fixed = false;
        copy.equation = {};
        copy.sourceBodyId.clear();
        copy.sourceEdgeId.clear();
        copy.radius *= transform.scale;
        for (int& point : copy.points) {
            point = ids.at(point);
        }
        ids[id] = AddCurve(copy);
    }
    const auto texts = data_.texts;
    for (const auto& text : texts) {
        if (ids.contains(text.anchor)) {
            data_.texts.push_back(Moved(text, transform));
            data_.texts.back().anchor = ids.at(text.anchor);
            data_.texts.back().id = data_.nextId++;
        }
    }
    const auto constraints = data_.constraints;
    for (SketchConstraint c : constraints) {
        const auto isCopied = [&](int id) { return ids.contains(id); };
        if (!Survives(c, transform) || !std::all_of(c.points.begin(), c.points.end(), isCopied) ||
            !std::all_of(c.curves.begin(), c.curves.end(), isCopied)) {
            continue;
        }
        for (int& id : c.points) {
            id = ids.at(id);
        }
        for (int& id : c.curves) {
            id = ids.at(id);
        }
        c.id = data_.nextId++;
        data_.constraints.push_back(std::move(c));
    }
    return {};
}

EditError SketchEditor::PatternRectangular(
    const SketchSelection& selection, int columns, int rows, double spacingU, double spacingV) {
    if (columns < 1 || rows < 1 || columns * rows < 2) {
        return "A pattern needs at least two copies";
    }
    return Edit([&]() -> EditError {
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                if (row == 0 && column == 0) {
                    continue;
                }
                SketchTransform t;
                t.shift = {column * spacingU, row * spacingV};
                if (auto error = Copy(selection, t); !error.empty()) {
                    return error;
                }
            }
        }
        return {};
    });
}

EditError SketchEditor::PatternCircular(
    const SketchSelection& selection, const Vec2& center, int count, double totalAngleDegrees) {
    if (count < 2) {
        return "A pattern needs at least two copies";
    }
    const bool full = std::abs(std::abs(totalAngleDegrees) - 360.0) < 1.0e-9;
    const double step = totalAngleDegrees / (full ? count : count - 1);
    return Edit([&]() -> EditError {
        for (int i = 1; i < count; ++i) {
            SketchTransform t;
            t.center = center;
            t.angleDegrees = step * i;
            if (auto error = Copy(selection, t); !error.empty()) {
                return error;
            }
        }
        return {};
    });
}

EditError SketchEditor::Mirror(const SketchSelection& selection) {
    return Edit([&]() -> EditError {
        const char* request = "Select what to mirror, and then the mirror line";
        if (selection.curves.empty() || !IsLine(CurveRef(selection.curves.back()))) {
            return request;
        }
        const int axisId = selection.curves.back();
        SketchSelection sources = selection;
        sources.curves.pop_back();
        const auto points = PointsOf(sources);
        if (points.empty()) {
            return request;
        }
        const auto axis = Geometry(axisId);
        std::map<int, int> ids;
        std::vector<SketchConstraint> symmetric;
        for (const int id : points) {
            const Vec2 at = PointRef(id).at;
            const Vec2 foot = PointAt(axis, ParameterAt(axis, at));
            if (Distance(at, foot) < kTolerance) {
                ids[id] = id; // On the mirror line, so both halves meet here.
                if (!Contains(CurveRef(axisId).points, id)) {
                    TryConstrain({0, SketchConstraintKind::PointOnCurve, {id}, {axisId}, 0.0, false});
                }
                continue;
            }
            ids[id] = AddPoint({2.0 * foot.u - at.u, 2.0 * foot.v - at.v});
            symmetric.push_back({0, SketchConstraintKind::Symmetric, {id, ids[id]}, {axisId}, 0.0, false});
        }
        for (const int id : sources.curves) {
            SketchCurve copy = CurveRef(id);
            copy.construction = copy.construction && !copy.fixed;
            copy.fixed = false;
            copy.equation = {};
            copy.sourceBodyId.clear();
            copy.sourceEdgeId.clear();
            for (int& point : copy.points) {
                point = ids.at(point);
            }
            if (copy.kind == SketchCurveKind::Arc) {
                std::swap(copy.points[1], copy.points[2]); // The mirror turns its direction around.
            }
            if (copy.kind == SketchCurveKind::Circle && copy.points == CurveRef(id).points) {
                continue; // A circle centered on the line is its own mirror image.
            }
            const int copyId = AddCurve(copy);
            if (copy.kind == SketchCurveKind::Circle) {
                symmetric.push_back({0, SketchConstraintKind::Equal, {}, {id, copyId}, 0.0, false});
            }
        }
        for (const auto& constraint : symmetric) {
            TryConstrain(constraint);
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

std::vector<std::pair<double, int>> SketchEditor::Crossings(const ProfileCurve& curve, int except) const {
    std::vector<std::pair<double, int>> out;
    for (const auto& other : data_.curves) {
        if (other.id == except) {
            continue;
        }
        for (const auto& at : kernel::IntersectCurves(curve, Geometry(other.id))) {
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
