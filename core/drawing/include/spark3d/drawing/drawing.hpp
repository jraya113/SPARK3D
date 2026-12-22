#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::drawing {

using kernel::Vec2;
using kernel::Vec3;

/// How a view lies in the model: `right` and `up` on the paper, and `right` x `up` points to the
/// viewer. A view shows model point p at (p * right, p * up), in millimetres of the model.
struct Frame {
    Vec3 right{1.0, 0.0, 0.0};
    Vec3 up{0.0, 0.0, 1.0};
};

enum class StandardView { Front,
                          Back,
                          Left,
                          Right,
                          Top,
                          Bottom,
                          Isometric };

/// Which side of a view its neighbours show. Third angle puts the view from the right at the right.
enum class Projection { ThirdAngle,
                        FirstAngle };

enum class ViewKind { Base,
                      Projected,
                      Auxiliary,
                      Section,
                      Detail };

struct View {
    int id = 0;
    ViewKind kind = ViewKind::Base;
    int parent = 0; // 0 for a base view
    Frame frame{};
    bool pictorial = false; // Isometric, so lengths in it are not true
    Vec2 at{};              // Where the origin of the model is on the sheet, in mm from its lower left corner
    double scale = 1.0;
    bool scaleOfParent = false;
    /// Unit vector on the sheet from the parent to this view. It fixes the frame of a projected,
    /// auxiliary or section view, and the view can only be moved along it.
    Vec2 direction{};
    bool hiddenLines = false;
    bool tangentEdges = true;
    bool centerMarks = true;
    bool showLabel = false;
    std::string name; // Letter of a section or detail view
    /// Section views: ends of the cutting line, in the coordinates of the parent view.
    Vec2 cutFrom{};
    Vec2 cutTo{};
    /// Detail views: the circle in the parent view that is enlarged.
    Vec2 detailCenter{};
    double detailRadius = 0.0;
};

/// The part of an edge that a dimension holds on to.
enum class AnchorKind {
    Start,
    End,
    Middle,
    Center, // Of a circle or arc
    Low,    // The ends of a circle that is seen from the side
    High,
    Whole, // A straight line or a circle
};

/// Ties a dimension to an edge of the model, so that it follows the model.
struct Anchor {
    std::string body;
    std::string edge;
    AnchorKind kind = AnchorKind::Start;
    Vec2 last{}; // Where it was in the view the last time that the edge existed
};

enum class DimensionKind { Horizontal,
                           Vertical,
                           Aligned,
                           Radius,
                           Diameter,
                           Angle };

enum class ToleranceKind { None,
                           Symmetric, // 20 ±0.1
                           Deviation, // 20 with +0.2 above -0.1
                           Limits };  // 20.2 above 19.9

struct Dimension {
    int id = 0;
    int view = 0;
    DimensionKind kind = DimensionKind::Aligned;
    std::vector<Anchor> anchors; // One for a radius or a diameter, otherwise two
    Vec2 textAt{};               // In the coordinates of the view
    std::string prefix;
    std::string suffix;
    int decimals = 2;
    ToleranceKind tolerance = ToleranceKind::None;
    double upper = 0.0; // Added to the size
    double lower = 0.0; // Added to the size, so usually negative
};

struct Note {
    int id = 0;
    int view = 0; // The view that the arrow points into, or 0
    Vec2 at{};    // Left end of the first line, on the sheet
    std::string text;
    double height = 3.5;
    std::optional<Vec2> tip; // Of the arrow, in the coordinates of the view
};

struct Sheet {
    int id = 0;
    std::string name;
    double width = 420.0;
    double height = 297.0;
    std::vector<View> views;
    std::vector<Dimension> dimensions;
    std::vector<Note> notes;
};

/// What the user types into the title block. Empty fields take their value from the document.
struct TitleBlock {
    std::string title;
    std::string number;
    std::string author;
    std::string revision;
    std::string date;
};

struct Drawing {
    int nextId = 1;
    Projection projection = Projection::ThirdAngle;
    TitleBlock titleBlock;
    std::vector<Sheet> sheets;
};

struct SheetSize {
    const char* name;
    double width;
    double height;
};

/// ISO 5457 and ASME Y14.1 sizes, wide side at the bottom unless the name says otherwise.
inline constexpr std::array kSheetSizes{
    SheetSize{"A4", 297.0, 210.0}, SheetSize{"A4 upright", 210.0, 297.0}, SheetSize{"A3", 420.0, 297.0},
    SheetSize{"A2", 594.0, 420.0}, SheetSize{"A1", 841.0, 594.0}, SheetSize{"A0", 1189.0, 841.0},
    SheetSize{"ANSI A", 279.4, 215.9}, SheetSize{"ANSI B", 431.8, 279.4}, SheetSize{"ANSI C", 558.8, 431.8},
    SheetSize{"ANSI D", 863.6, 558.8}, SheetSize{"ANSI E", 1117.6, 863.6}};

/// ISO 5455 scales, largest first.
inline constexpr std::array kScales{50.0, 20.0, 10.0, 5.0, 2.0, 1.0, 0.5,
                                    0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001};

/// "1:2" or "5:1".
[[nodiscard]] std::string ScaleText(double scale);
/// Reads "1:2", "5:1" or a plain number. Nothing when the text is no usable scale.
[[nodiscard]] std::optional<double> ParseScale(const std::string& text);

[[nodiscard]] Vec3 TowardViewer(const Frame& frame);
[[nodiscard]] Vec2 Project(const Frame& frame, const Vec3& point);
[[nodiscard]] Frame FrameOf(StandardView view);

[[nodiscard]] Vec2 ToSheet(const View& view, const Vec2& at);
[[nodiscard]] Vec2 FromSheet(const View& view, const Vec2& at);

// --- Finding things ---
[[nodiscard]] const View* FindView(const Sheet& sheet, int id);
[[nodiscard]] View* FindView(Sheet& sheet, int id);
[[nodiscard]] const Dimension* FindDimension(const Sheet& sheet, int id);
[[nodiscard]] Dimension* FindDimension(Sheet& sheet, int id);
[[nodiscard]] const Note* FindNote(const Sheet& sheet, int id);
[[nodiscard]] Note* FindNote(Sheet& sheet, int id);

// --- Changing a drawing. `sheet` always belongs to `drawing`. ---
/// A drawing with one empty A3 sheet.
[[nodiscard]] Drawing NewDrawing();
/// Adds an empty sheet of the same size as the last one.
Sheet& AddSheet(Drawing& drawing);
/// Gives the view an ID, and a letter when it is a section or a detail. Works out the frame and
/// the scale of a view that depends on another one. Returns the ID.
int AddView(Drawing& drawing, Sheet& sheet, View view);
int AddDimension(Drawing& drawing, Sheet& sheet, Dimension dimension);
int AddNote(Drawing& drawing, Sheet& sheet, Note note);
/// Removes a view, dimension or note. A view takes everything along that depends on it.
void Remove(Sheet& sheet, int id);
/// Works out the frames and scales that depend on another view again. Call it after a change to a
/// view or to the projection.
void UpdateDependents(const Drawing& drawing, Sheet& sheet);
/// Moves a view and the views made from it. Projected views stay in line with their parent.
void MoveView(Sheet& sheet, int id, const Vec2& by);
/// The middle of what a view shows, in its own coordinates.
using CenterOf = std::function<Vec2(const Sheet&, const View&)>;
/// Runs `change`, which may edit scales, frames and the projection, but not the list of views.
/// Afterwards every view is about where it was on the sheet, and in line with its parent.
void ChangeInPlace(const Drawing& drawing, Sheet& sheet, const CenterOf& centerOf, const std::function<void()>& change);

/// The direction that a view next to `parent` has when it is placed towards `to`: straight, or
/// diagonal for an isometric view.
struct Placement {
    Vec2 direction{};
    bool pictorial = false;
};
[[nodiscard]] Placement PlacementTowards(const Vec2& parentCenter, const Vec2& to);

} // namespace spark3d::drawing
