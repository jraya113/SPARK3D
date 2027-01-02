#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::drawing {

/// Between dimension lines beside each other, and between the part and the first one, in mm on the sheet.
inline constexpr double kDimensionStep = 10.0;
inline constexpr double kDimensionStart = 10.0;

// --- Several dimensions at once ---

enum class SetKind { Baseline,   // All from the first anchor, stacked
                     Chain,      // From one to the next on one line
                     Ordinate }; // Only numbers, measured from the first anchor

/// The level or upright dimensions between the anchors, with their lines at `textAt`. The side of the anchors
/// on which it lies decides about the direction.
[[nodiscard]] kernel::Result<std::vector<Dimension>> MakeDimensionSet(const View& view, const ViewGeometry& geometry,
                                                                      const std::vector<Anchor>& picked, const Vec2& textAt, SetKind kind);

struct AutoOptions {
    bool overall = true;
    bool holes = true;                               // Diameters, once for all circles of a size
    bool radii = true;                               // The same for arcs
    std::optional<SetKind> places = SetKind::Baseline; // Of holes and steps, or nothing
    double unit = 1.0;                               // Millimeters in the unit of the numbers
    bool onlyHidden = false;                         // Places of hidden edges only, such as of a floor inside
    std::set<long long> knownHoles{};                // In that case: the radii in 0.001 mm of holes that a note describes
};
/// The circles through the middles of holes that lie around another circle, such as in a flange.
[[nodiscard]] std::vector<const SourceEdge*> BoltCirclesOf(const ViewGeometry& geometry);
/// The dimensions that a view of a simple part needs. Leaves out what `have` already says.
[[nodiscard]] std::vector<Dimension> AutoDimensions(const View& view, const ViewGeometry& geometry, const std::vector<Dimension>& have,
                                                    const AutoOptions& options);

/// Puts the level and upright dimensions of a view at even distances around it, short ones closest to the part,
/// with their texts in the middle. `clear` also makes gaps in extension lines that cross other dimensions.
/// Level numbers in upright lines need more room when they are long, so they depend on the standard and the unit.
void ArrangeDimensions(std::vector<Dimension>& dimensions, const View& view, const ViewGeometry& geometry, bool clear,
                       DimensionStandard standard = DimensionStandard::Asme, double unit = 1.0, const Styles& styles = {});

/// Adds the automatic dimensions of these views to the sheet and arranges what is around them. What another view
/// of the sheet already says is left out. Returns how many it added.
int DimensionViews(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const AutoOptions& options);

/// The sizes of the model that a view can show and that its sheet does not have yet, by the IDs of ModelDimension.
[[nodiscard]] std::vector<const ViewSize*> SizesToRetrieve(const Sheet& sheet, const View& view, const ViewGeometry& geometry);
/// Adds those that `wanted` names, each to the first of the views that can show it, and arranges what is around
/// the views. An empty `wanted` takes all. Returns how many it added.
int RetrieveSizes(Drawing& drawing, Sheet& sheet, const std::vector<int>& views, const Model& model, const std::set<std::string>& wanted, double unit);

/// Whether at least three points lie on one circle, or in one line, within `tolerance`.
[[nodiscard]] bool AreOnCircle(const std::vector<Vec2>& points, double tolerance);

// --- Balloons ---

/// Adds a balloon for every part that the view shows and the sheet has no balloon for. Returns how many.
int AddBalloons(Drawing& drawing, Sheet& sheet, const View& view, const ViewGeometry& geometry, const DocumentInfo& info);

enum class BalloonSide { Around,
                         Above,
                         Below,
                         Left,
                         Right };
/// Puts the balloons of a view in lines beside it, in the order of what they point at.
void AlignBalloons(Sheet& sheet, const View& view, const ViewGeometry& geometry, BalloonSide side);
/// Numbers the parts in the order in which the balloons of the view stand around it, clockwise from the upper left.
void NumberByBalloons(Drawing& drawing, const Sheet& sheet, const View& view, const ViewGeometry& geometry, const DocumentInfo& info);
/// The parts in the order of their numbers.
[[nodiscard]] std::vector<Part> InOrder(std::vector<Part> parts, const std::vector<std::string>& order);

/// The number of a part in the parts list and in its balloon.
[[nodiscard]] std::string ItemOf(const std::vector<Part>& parts, std::size_t index);

/// How many there are of a part.
[[nodiscard]] int QuantityOf(const Part& part);

} // namespace spark3d::drawing
