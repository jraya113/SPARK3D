#pragma once

#include "spark3d/document/parameter_table.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/sketch/parametric_sketch.hpp"
#include "spark3d/sketch/sketch_freedom.hpp"
#include "spark3d/sketch/sketch_solver.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::sketch {

struct ProjectedDatum; // In datum_projection.hpp

struct SketchSelection {
    std::vector<int> points;
    std::vector<int> curves;
    std::vector<int> constraints;

    [[nodiscard]] bool Empty() const { return points.empty() && curves.empty() && constraints.empty(); }
};

/// Where a click lands: on a point, on a curve, or on neither.
struct SketchClick {
    kernel::Vec2 at{};
    int point = 0;
    int curve = 0;
    bool middle = false; // In the middle of the line `curve`
    bool origin = false; // On the origin of the sketch
    int crossing = 0;    // A second curve that crosses `curve` here
    bool level = false;   // On the round curve `curve`, straight beside its center
    bool upright = false; // On the round curve `curve`, straight above or below its center
    /// An edge of the model that is not in the sketch yet. The click is on an end, on the center or, with
    /// `middle`, in the middle of it. Drawing there projects the edge.
    std::shared_ptr<const ProjectedEdge2D> edge{};
};

/// The curves that carry the sizes of a straight slot.
struct SlotSides {
    int middle = 0; // The construction line between the centers of its ends
    int capA = 0;
    int capB = 0;
};

/// What SketchEditor::AutoDimension adds.
struct AutoDimensions {
    bool constraints = true; // Level, upright, square and smooth, where the lines already are so
    bool dimensions = true;
    bool fromCenter = true; // Also the place, measured from the origin
};

/// Empty when an edit worked, otherwise the reason why the sketch was left as it was.
using EditError = std::string;

/// Moves geometry: first turned and scaled around `center`, then shifted.
struct SketchTransform {
    kernel::Vec2 shift{};
    kernel::Vec2 center{};
    double angleDegrees = 0.0;
    double scale = 1.0;
};

/// Moves the geometry to where its constraints want it. For DocumentSession::SetSketchSolver.
EditError SolveConstraints(document::SketchData& sketch);

/// Draws and changes a 2D sketch. Every change is solved at once, so the geometry always meets
/// its constraints, and a change that has no solution is refused. Zero Qt dependencies.
class SketchEditor {
public:
    SketchEditor() = default;
    explicit SketchEditor(document::SketchData sketch);

    [[nodiscard]] const document::SketchData& Data() const { return data_; }
    [[nodiscard]] const SolveResult& Status() const { return status_; }
    /// What can still move.
    [[nodiscard]] const SketchFreedom& Freedom() const;
    /// In how many ways the sketch can still move, or a negative number when that is not known.
    [[nodiscard]] int WaysToMove() const;
    /// Whether there is something in the sketch, and nothing of it can move.
    [[nodiscard]] bool IsFullyConstrained() const { return !data_.points.empty() && Freedom().Empty(); }

    /// The parameters that formulas may use. With them, dimensions follow the ones that their formulas
    /// name. Without them, that waits until the document takes the sketch.
    void SetParameters(document::ParameterTable parameters) { parameters_ = std::move(parameters); }
    /// The value of a formula with these parameters and the dimensions of the sketch.
    [[nodiscard]] kernel::Result<double> Evaluate(std::string_view formula) const;

    /// An editor that leaves out every new constraint and never solves, which is fast enough to show
    /// a shape while the pointer moves.
    [[nodiscard]] static SketchEditor Preview(document::SketchData sketch = {});

    /// Runs several edits as one undo step. When one returns an error, all are taken back.
    EditError Edit(const std::function<EditError()>& edits);
    [[nodiscard]] bool CanUndo() const { return !undo_.empty(); }
    [[nodiscard]] bool CanRedo() const { return !redo_.empty(); }
    void Undo();
    void Redo();
    /// The sketch as it was before each edit, the oldest first.
    [[nodiscard]] const std::vector<document::SketchData>& Steps() const { return undo_; }
    /// Puts another version of the sketch in its place, as one undo step.
    EditError Replace(document::SketchData sketch) {
        return Edit([&]() -> EditError {
            data_ = std::move(sketch);
            return {};
        });
    }
    /// What the last edit wanted, when it was refused. FindConflict tells what stands against it.
    [[nodiscard]] const std::optional<document::SketchData>& Refused() const { return refused_; }
    void ForgetRefused() { refused_.reset(); }

    // --- Drawing. These return the new ID and must run inside Edit. ---
    int AddPoint(const kernel::Vec2& at);
    int AddLine(int start, int end, bool construction = false);
    int AddCircle(int center, double radius, bool construction = false);
    /// Counter-clockwise from start to end.
    int AddArc(int center, int start, int end, bool construction = false);
    int AddSpline(const std::vector<int>& through, bool construction = false);
    /// A smooth curve that these points pull towards them. It starts at the first one and ends at the last one.
    int AddControlSpline(const std::vector<int>& controls, bool construction = false);

    /// `along` is the end of one half axis, and `other` the length of the other one.
    int AddEllipse(int center, int along, double other, bool construction = false);

    /// The point for a click: the one that is there, or a new one that is tied to what was clicked.
    int PointFor(const SketchClick& click);
    /// The origin of the sketch as a point that never moves. It is added when it is missing.
    int OriginPoint();
    /// A construction line along the first axis of the sketch, or along the second one, that never moves.
    int AxisLine(bool second = false);
    [[nodiscard]] static bool IsAxisLine(const document::SketchCurve& curve);
    /// A projected plane or axis of the model. Like the axes of the sketch, it has no ends.
    [[nodiscard]] static bool IsDatumLine(const document::SketchCurve& curve);
    /// A straight slot around two points that exist.
    SlotSides AddSlotAround(int centerA, int centerB, double radius);

    // --- Shapes made of several curves, with the constraints that keep their form ---
    EditError AddPolygon(const kernel::Vec2& center, const kernel::Vec2& corner, int sides);
    /// A straight slot around the line from `a` to `b`, with round ends.
    EditError AddSlot(const kernel::Vec2& a, const kernel::Vec2& b, double radius);
    EditError AddArcThrough(const kernel::Vec2& start, const kernel::Vec2& middle, const kernel::Vec2& end);
    /// Rounds the corner where exactly two lines meet.
    EditError FilletCorner(int point, double radius);
    /// Cuts the same length off both lines of a corner.
    EditError ChamferCorner(int point, double distance);

    /// Adds a text, or replaces the one with the same ID and keeps its anchor. The anchor of a new
    /// one is a point that must exist.
    EditError SetText(document::SketchText text);
    /// Draws a curve that follows an equation, at places that were computed from it. `curve` is one
    /// that is already there and changes, or 0.
    EditError SetEquation(int curve, const document::CurveEquation& equation, const std::vector<kernel::Vec2>& places,
                          bool construction = false);
    EditError RemoveText(int id);

    /// Adds a picture with its lower left corner at `at`, or replaces the one with the same ID and keeps
    /// its line. It goes when its line is deleted.
    EditError SetImage(document::SketchImage image, const kernel::Vec2& at = {}, double width = 100.0);

    /// Adds curves and points of a drawing. Ends that meet become one point. A drawing that is too
    /// large to solve is fixed in place, and `fixed` says so.
    EditError Insert(const std::vector<kernel::ProfileCurve>& curves, const std::vector<kernel::Vec2>& points,
                     bool construction = false, bool* fixed = nullptr);

    /// Adds an edge of the model, or moves the copy that is already there to where the edge is now.
    EditError Project(const ProjectedEdge2D& edge);
    /// The same for a plane, an axis or a point of the model.
    EditError Project(const ProjectedDatum& datum);

    // --- Constraints ---
    EditError Constrain(document::SketchConstraint constraint);
    /// Adds the constraint if it fits and says something new. For relations found while drawing.
    bool TryConstrain(document::SketchConstraint constraint);
    /// Adds those that fit and say something new.
    void TryConstrainAll(const std::vector<document::SketchConstraint>& wanted);
    /// Builds the constraint that `kind` makes of the selection. The error says what to select.
    EditError ConstrainSelection(document::SketchConstraintKind kind, const SketchSelection& selection);

    /// Puts lines on the line that was selected first.
    EditError MakeCollinear(const SketchSelection& selection);

    struct Dimension {
        document::SketchConstraint constraint; // With the present size as its value
        std::string label;
    };
    /// What a dimension of this selection measures. Empty when the selection does not fit one.
    [[nodiscard]] std::optional<Dimension> DimensionOf(const SketchSelection& selection) const;
    /// `formula` says where the value comes from, or is empty for a plain number.
    EditError SetDimension(int constraintId, double value, const std::string& formula = {});
    /// Adds a dimension with its present size. When the other constraints already set that size, it
    /// becomes driven. Returns its ID, or 0 when that failed.
    int AddDimension(document::SketchConstraint dimension);
    /// Adds constraints and sizes to the selection, or to everything, until nothing can move any more.
    EditError AutoDimension(const SketchSelection& selection, const AutoDimensions& wanted, int* added = nullptr);
    /// Moves the selection and lets the curves between it and the rest follow, with their sizes.
    EditError Stretch(const SketchSelection& selection, const kernel::Vec2& shift);
    /// Where curves of the profile end without meeting another one.
    [[nodiscard]] std::vector<kernel::Vec2> OpenEnds() const;
    /// Turns dimensions into ones that only show a size, and back.
    EditError ToggleDriven(const std::vector<int>& constraints);
    /// Shows a dimension somewhere else. Repeated moves join into one undo step, as with MovePoint.
    void PlaceDimension(int constraintId, const kernel::Vec2& place);

    // --- Changes ---
    /// Moves a point as far as the constraints allow. Repeated moves join into one undo step until
    /// EndMove.
    EditError MovePoint(int point, const kernel::Vec2& to);
    void EndMove() { moving_ = false; }
    /// While this is on, a move keeps what the drawing shows, such as tangent and parallel curves, also
    /// without constraints for it. The sketch stores none of that.
    void SetKeepRelations(bool on) { keepRelations_ = on; }
    [[nodiscard]] bool KeepsRelations() const { return keepRelations_; }
    /// What the present or last move keeps in this way.
    [[nodiscard]] const std::vector<document::SketchConstraint>& Relations() const { return relations_; }
    EditError Remove(const SketchSelection& selection);
    EditError ToggleConstruction(const std::vector<int>& curves);
    /// Turns lines into centerlines, which are construction lines too, and back.
    EditError ToggleCenterline(const std::vector<int>& curves);
    /// Removes the piece of a line, circle or arc at `at`, up to the curves that cross it.
    EditError Trim(int curve, const kernel::Vec2& at);
    /// Lengthens the end nearest to `at` up to the next curve.
    EditError Extend(int curve, const kernel::Vec2& at);
    EditError Split(int curve, const kernel::Vec2& at);
    /// Adds a copy at a distance: outwards for closed shapes, to the left for open ones. A single
    /// curve stands for the whole chain it belongs to.
    EditError Offset(const std::vector<int>& curves, double distance);
    EditError Transform(const SketchSelection& selection, const SketchTransform& transform, bool copy);
    EditError PatternRectangular(const SketchSelection& selection, int columns, int rows,
                                 double spacingU, double spacingV);
    EditError PatternCircular(const SketchSelection& selection, const kernel::Vec2& center, int count,
                              double totalAngleDegrees);
    /// Adds a mirrored copy that stays symmetric. The last selected line is the mirror line.
    EditError Mirror(const SketchSelection& selection);

private:
    /// Makes two points, lines or circles symmetric
    EditError MakeSymmetric(const std::vector<int>& lines, const SketchSelection& selection, const std::vector<int>& points, std::size_t curveCount);

    struct Chain {
        std::vector<int> curves;
        std::vector<bool> reversed;
        bool closed = false;
    };

    /// Solves, and does so again when a dimension follows one that has changed.
    [[nodiscard]] SolveResult SolveWithFormulas(document::SketchData& sketch, const std::vector<int>& dragged, EditError& error) const;
    int PointOnEdge(const SketchClick& click);
    document::SketchPoint& PointRef(int id);
    document::SketchCurve& CurveRef(int id);
    int AddCurve(document::SketchCurve curve);
    struct Corner {
        int lines[2] = {0, 0};
        kernel::Vec2 away[2]{}; // Unit vectors along the lines, away from the corner
        double lengths[2] = {0.0, 0.0};
    };
    EditError FindCorner(int point, Corner& corner) const;
    /// Ends both lines `back` before their corner, and returns the two new points.
    EditError CutCorner(int point, const Corner& corner, double back, int (&ends)[2]);
    [[nodiscard]] kernel::ProfileCurve Geometry(int curve) const;
    [[nodiscard]] bool IsUsed(int point) const;
    [[nodiscard]] bool IsHeld(int point) const; // By a Fixed constraint
    [[nodiscard]] std::vector<int> CurvesAt(int point) const;
    [[nodiscard]] std::vector<int> PointsOf(const SketchSelection& selection) const;
    /// Where other curves cross this one, as parameters between 0 and 1 with the crossing curve.
    [[nodiscard]] std::vector<std::pair<double, int>> Crossings(const kernel::ProfileCurve& curve,
                                                                int except) const;
    [[nodiscard]] std::optional<Chain> ChainOf(const std::vector<int>& curves) const;
    /// Drops constraints that name something which is gone, and points that nothing uses any more.
    void DropDangling(const std::vector<int>& maybeUnused);
    EditError Copy(const SketchSelection& selection, const SketchTransform& transform);
    int NewPointOn(const kernel::Vec2& at, int curve);
    void AddObviousConstraints(const std::vector<document::SketchCurve>& curves);
    void AddMissingSizes(const std::vector<document::SketchCurve>& curves, const std::vector<int>& points, bool fromCenter);

    document::SketchData data_;
    SolveResult status_;
    std::vector<document::SketchData> undo_;
    std::vector<document::SketchData> redo_;
    std::optional<document::SketchData> refused_;
    int depth_ = 0;
    bool moving_ = false;
    bool keepRelations_ = false;
    std::vector<document::SketchConstraint> relations_;
    bool preview_ = false;
    std::optional<document::ParameterTable> parameters_;
    mutable std::optional<SketchFreedom> freedom_; // Computed when it is asked for
};

} // namespace spark3d::sketch
