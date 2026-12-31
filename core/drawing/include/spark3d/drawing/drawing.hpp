#pragma once

#include "spark3d/drawing/building_view.hpp"
#include "spark3d/drawing/paper.hpp"
#include "spark3d/drawing/styles.hpp"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <utility>
#include <vector>

namespace spark3d::drawing {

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
                      Detail,
                      Draft }; // Only what the user draws in it, without a model

/// A stretch that a view leaves out, so that a long part fits on the sheet. What lies on its two
/// sides moves together.
struct ViewBreak {
    bool upright = true; // The break lines are upright, so the view gets less wide
    double from = 0.0;   // In the coordinates of the view
    double to = 0.0;
    bool ofParent = false; // Taken over from the view that this one lines up with
};
/// Between the two break lines, in mm on the sheet.
inline constexpr double kBreakGap = 4.0;

/// A part of a view, in the coordinates of the view.
struct Region {
    bool round = false;
    Vec2 from{}; // One corner of a rectangle, or the middle of a circle
    Vec2 to{};   // The opposite corner, or a point on the circle

    [[nodiscard]] bool Contains(const Vec2& at, double slack = 0.0) const;
    [[nodiscard]] Vec2 Low() const;
    [[nodiscard]] Vec2 High() const;
    /// Which part of the line from `start` to `end` lies inside, from 0 to 1. The first is not less than
    /// the second when no part does.
    [[nodiscard]] std::pair<double, double> Inside(const Vec2& start, const Vec2& end) const;
};

/// A place where a view shows the inside of the model.
struct BreakOut {
    std::vector<Vec2> outline; // In the coordinates of the view, without the first point at the end
    bool smooth = true;        // A curve goes through the points
    /// How much is taken away, from the front of the model. Nothing: to the middle of the nearest hole
    /// inside the outline, or of the model.
    std::optional<double> depth{};
};

/// A cut without anything behind it. The line is drawn in another view, at a right angle to its paper.
struct Slice {
    int source = 0; // That view
    Vec2 from{};
    Vec2 to{};
};

/// Other positions of moving parts, drawn over a view in thin lines with dashes and dots.
struct Overlay {
    enum class Kind { Arrangement, // The one with the ID `arrangement`
                      Turn,        // The joint `target` at `value` degrees
                      Slide,       // The joint `target` at `value` mm
                      Parameter }; // The parameter `target` with this value
    Kind kind = Kind::Arrangement;
    int arrangement = 0;
    std::string target{};
    double value = 0.0;

    friend bool operator==(const Overlay&, const Overlay&) = default;
};

/// Which center marks and center lines a view draws by itself.
struct CenterOptions {
    bool marks = true;     // Circles that are seen from the front
    bool lines = true;     // Round faces that are seen from the side
    bool arcs = false;     // Rounded corners
    bool patterns = false; // The circle on which holes of one size lie at even distances
    double smallest = 0.0; // Radius in mm
    double largest = 0.0;  // 0 for no limit

    friend bool operator==(const CenterOptions&, const CenterOptions&) = default;
};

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
    bool threads = true; // Lines that stand for threads
    bool centerMarks = true;
    bool showLabel = false;
    std::string name; // Letter of a section or detail view
    /// Section views: ends of the cutting line, in the coordinates of the parent view.
    Vec2 cutFrom{};
    Vec2 cutTo{};
    std::vector<Vec2> cutBends{}; // Where the line changes its direction in between
    /// Stretches of the line on a slant are turned flat, so that the section shows their true size. Otherwise
    /// they look shorter.
    bool cutUnfolds = true;
    /// The IDs of the bodies that are drawn whole where a section or a break-out cuts the others, such as bolts,
    /// nuts and shafts.
    std::vector<std::string> whole{};
    /// Detail views: the circle in the parent view that is enlarged.
    Vec2 detailCenter{};
    double detailRadius = 0.0;
    std::optional<Vec2> detailHalf{}; // Half the width and height of a rectangle, instead of the circle
    std::vector<ViewBreak> breaks;
    std::optional<Region> crop{}; // Only this part is shown
    std::vector<BreakOut> breakOuts{};
    std::vector<Slice> slices{}; // When there are any, the view shows only them
    bool annotations = false; // Shows what is annotated on the model, as far as it faces the viewer
    bool shaded = false;      // The faces have the colors of the parts
    /// A base view of the flat pattern of this sheet metal body, instead of the model as it is.
    std::string flat{};
    bool bendNotes = true; // Direction, angle and radius beside each bend of a flat pattern
    int arrangement = 0;      // Of a base view: how the parts stand, see Arrangement. 0 as they belong together
    int source = 0;           // Of a base view: the file that it shows, see Source. Ask SourceOf
    /// Of a base view: the IDs of the bodies that it shows, and no others. Empty for all of them. Ask BodiesOf
    std::vector<std::string> bodies{};
    bool isFree = false;      // Can be moved out of line with its parent
    std::vector<Overlay> overlays{};
    CenterOptions centers{}; // Only counts with `centerMarks`
    std::optional<BuildingView> building{}; // A base view of the building instead of the bodies. Its frame is FrameOf this
};

/// Whether other views can be made from the sides of this one.
[[nodiscard]] inline bool HasSides(const View& view) { return view.flat.empty() && !view.building && !view.pictorial && view.kind != ViewKind::Draft; }
/// The cutting line of a section view, with its bends.
[[nodiscard]] std::vector<Vec2> CutLineOf(const View& view);
/// Whether a section view turns parts of its line flat, so that not everything in it is where it is in the model.
[[nodiscard]] bool IsUnfolded(const View& view);
/// What a detail view shows of its parent.
[[nodiscard]] Region DetailRegion(const View& view);
/// Which way a section with this cutting line looks, when its view goes to `to`: a direction on the sheet, square
/// to the first stretch of the line. All in the coordinates of the parent view.
[[nodiscard]] Vec2 AcrossCut(const std::vector<Vec2>& line, const Vec2& to);
/// Turns the last stretch of a half section around, when it leads away from a view in this direction. The viewer
/// then looks into the quarter that is cut out.
void OpenTowards(std::vector<Vec2>& line, const Vec2& viewer);
/// Whether a line can go on to `next`: it never comes back over what it has cut.
[[nodiscard]] bool MayCutTo(const std::vector<Vec2>& line, const Vec2& next);

/// The part of an edge that a dimension holds on to.
enum class AnchorKind {
    Start,
    End,
    Middle,
    Center, // Of a circle or arc
    Low,    // The ends of a circle that is seen from the side
    High,
    Whole, // A straight line or a circle
    /// The sides of a circle that are closest to and farthest from the other end of the dimension.
    Nearest,
    Farthest,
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
                           Angle,
                           ArcLength,
                           OrdinateX,   // How far the second anchor is to the side of the first one
                           OrdinateY }; // How far it is above or below
[[nodiscard]] constexpr bool IsRound(DimensionKind kind) {
    return kind == DimensionKind::Radius || kind == DimensionKind::Diameter || kind == DimensionKind::ArcLength;
}
[[nodiscard]] constexpr bool IsOrdinate(DimensionKind kind) {
    return kind == DimensionKind::OrdinateX || kind == DimensionKind::OrdinateY;
}

/// The rules for how sizes are written and drawn.
enum class DimensionStandard { Asme, // ASME Y14.5-2018, in inches or millimeters
                               Iso };

enum class ToleranceKind { None,
                           Symmetric, // 20 ±0.1
                           Deviation, // 20 with +0.2 above -0.1
                           Limits };  // 20.2 above 19.9

struct Dimension {
    int id = 0;
    int view = 0;
    DimensionKind kind = DimensionKind::Aligned;
    std::vector<Anchor> anchors; // One for a radius, a diameter or the length of an arc, otherwise two
    Vec2 textAt{};               // In the coordinates of the view
    std::string prefix;
    std::string suffix;
    int decimals = 2;
    ToleranceKind tolerance = ToleranceKind::None;
    double upper = 0.0; // Added to the size
    double lower = 0.0; // Added to the size, so usually negative
    /// A theoretically exact size, in a box. Geometric tolerances say how far it may be off.
    bool basic = false;
    bool reference = false; // For information only, in parentheses
    double unit = 1.0;      // Millimeters in the unit of the text. Comes from the document, so files leave it out
    DimensionStandard standard = DimensionStandard::Asme; // Comes from the drawing, so files leave it out
    std::string fit{};      // Such as "H7", which the tolerance follows from. Only for sizes on the model
    bool jog = false;       // The line of a radius has a fold, because the center is far away
    bool clear = false;     // Its extension lines leave a gap where they cross other dimensions
    int style = 0;          // See Styles
    DimensionStyle look{};  // What that style says. Comes from the drawing, so files leave it out
};

enum class CenterKind { Mark,      // A cross on a circle
                        Line,      // Between two points, or midway between two lines
                        Pattern }; // A circle through the middles of holes

/// A center mark or center line that the user placed. It follows the model.
struct CenterItem {
    int id = 0;
    int view = 0;
    CenterKind kind = CenterKind::Mark;
    std::vector<Anchor> anchors; // One for a mark, two for a line and at least three for a pattern
};

enum class NoteKind { Text,
                      Hole,      // Says the size of the hole or thread at a circle
                      Chamfer,   // Says the size of a slanted edge, measured along another one
                      Bend,      // Says how a flat pattern is bent at a line
                      Punch };   // Says what is punched there and how often

struct Note {
    int id = 0;
    int view = 0; // The view that the arrow points into, or 0
    Vec2 at{};    // Left end of the first line, on the sheet
    std::string text;
    double height = 3.5; // 0 for that of its style
    std::optional<Vec2> tip; // Of the arrow, in the coordinates of the view
    NoteKind kind = NoteKind::Text;
    std::vector<Anchor> anchors{}; // The edges that a note measures
    int style = 0;                 // See Styles. The height above can be another one
};

enum class BalloonShape { Circle,
                          Split, // The number above how many there are
                          Hexagon,
                          Square,
                          Plain }; // A line below the number

/// The number of a part in the parts list, in a circle or another shape.
struct Balloon {
    std::string body;
    BalloonShape shape = BalloonShape::Circle;
};

/// A symbol that the user drew. See OwnSymbol.
struct OwnSign {
    int symbol = 0; // Its ID in the drawing
    double scale = 1.0;
    double angle = 0.0; // Degrees
    bool hasLeader = true;
    std::map<std::string, std::string> values{}; // For the names in angle brackets in its texts
};

/// Names a face, edge or axis that geometric tolerances refer to.
struct Datum {
    std::string letter;
};

enum class SurfaceProcess { Any,
                            Machined,      // Material has to be removed
                            NotMachined }; // Material must not be removed

struct SurfaceTexture {
    SurfaceProcess process = SurfaceProcess::Machined;
    std::string value; // Such as "Ra 3.2"
};

/// What a geometric tolerance limits, after ISO 1101 and ASME Y14.5.
enum class Characteristic { Straightness,
                            Flatness,
                            Roundness,
                            Cylindricity,
                            LineProfile,
                            SurfaceProfile,
                            Angularity,
                            Perpendicularity,
                            Parallelism,
                            Position,
                            Concentricity,
                            Symmetry,
                            Runout,
                            TotalRunout };

/// Another row of a feature control frame, below the first one.
struct ToleranceRow {
    /// Nothing in a composite frame: the row refines the one above and shares its sign.
    std::optional<Characteristic> characteristic;
    bool diameter = false;
    std::string value;
    std::vector<std::string> datums;
    bool operator==(const ToleranceRow&) const = default;
};

/// How far a tolerance goes around the part from where its arrow points.
enum class ToleranceReach { Feature,
                            AllAround, // Along the outline in this view: a circle on the bend of the arrow
                            AllOver }; // The whole surface: two circles

/// "(M)", "(L)" and the other modifiers in the texts become letters in a circle.
struct GeometricTolerance {
    Characteristic characteristic = Characteristic::Position;
    bool diameter = false; // The zone is round
    std::string value;
    std::vector<std::string> datums; // Up to three, the most important one first
    std::vector<ToleranceRow> more{};
    ToleranceReach reach = ToleranceReach::Feature;
};

enum class WeldKind { Fillet,
                      Square,
                      V,
                      Bevel,
                      U,
                      J,
                      FlareV,
                      FlareBevel,
                      Plug, // Also a slot
                      Spot, // Also a projection weld
                      Seam,
                      Back, // Also a backing weld
                      Surfacing,
                      Edge };

/// The shape that the face of a weld has to have.
enum class WeldContour { None,
                         Flush,
                         Convex,
                         Concave };

/// The weld on one side of a joint.
struct WeldSign {
    WeldKind kind = WeldKind::Fillet;
    std::string size;   // At the left of the sign, such as "5", "6x8", "a4" or "8 (10)"
    std::string length; // At the right, such as "30", or "30-60" for pieces of 30 every 60
    std::string angle;  // Of a groove, such as "60°"
    std::string root;   // Gap at the root of a groove
    WeldContour contour = WeldContour::None;
    std::string finish; // How the contour is made, such as "G" for grinding
    bool operator==(const WeldSign&) const = default;
};

/// How a weld symbol says on which side of the joint the weld is.
enum class WeldStandard {
    Aws, // What the arrow points at is below the line
    Iso, // What the arrow points at is on the solid line, and the other side on a dashed one
};

/// A weld symbol. At least one of the two sides has a weld.
struct Weld {
    std::optional<WeldSign> arrow = WeldSign{}; // On the side that the arrow points at
    std::optional<WeldSign> other;
    std::string tail; // The process or a reference
    bool allAround = false;
    bool onSite = false;
    bool staggered = false; // The pieces on one side lie across from the gaps on the other
    WeldStandard standard = WeldStandard::Aws;
};

/// The tail of a weld symbol without its number of places. A symbol that stands for several equal welds
/// says so in its tail, as in "135 TYP 4 PLACES", so that a printed sheet and an older file say it too.
struct WeldTail {
    std::string text;
    int places = 1;
};
[[nodiscard]] WeldTail SplitTail(const std::string& tail);
[[nodiscard]] std::string JoinTail(const WeldTail& tail);

/// What a symbol shows.
using Sign = std::variant<Balloon, Datum, SurfaceTexture, GeometricTolerance, Weld, OwnSign>;

/// A sign with an arrow to the model.
struct Symbol {
    int id = 0;
    int view = 0;
    Vec2 tip{}; // Of the arrow, in the coordinates of the view
    Vec2 at{};  // Of the sign, on the sheet
    Sign sign;
};

enum class TableKind { Parts,
                       Holes,
                       Revisions,
                       Welds,
                       Harness,      // A cable laid flat, to scale
                       HarnessWires, // Its wires, with their pins and lengths
                       HarnessPins,  // Its connectors, with what is at each pin
                       Bends,        // Of a flat pattern
                       Custom,       // What the user writes into it
                       Versions,     // The sizes of the part in its Table of Sizes, with what differs
                       Cuts };       // The members of frames, pipes and wires with their lengths and end angles
[[nodiscard]] constexpr bool IsOfHarness(TableKind kind) {
    return kind == TableKind::Harness || kind == TableKind::HarnessWires || kind == TableKind::HarnessPins;
}

struct Revision {
    std::string name;
    std::string description;
    std::string date;
};

/// A column of a parts list.
struct TableColumn {
    std::string key;     // "item", "qty", "number", "name", "material", or one of Part::values
    std::string title{}; // Empty for the usual one
    bool operator==(const TableColumn&) const = default;
};
/// A column of a parts list with a property of the parts has the key "property:" and the name in capital letters.
inline constexpr std::string_view kPropertyColumn = "property:";

/// The columns of a parts list that has none of its own.
[[nodiscard]] const std::vector<TableColumn>& UsualColumns();
/// What stands above a column.
[[nodiscard]] std::string TitleOf(const TableColumn& column);

struct Table {
    int id = 0;
    TableKind kind = TableKind::Parts;
    /// The corner that stays in place when the table grows: the lower right one of a parts list,
    /// the upper right one of a revision table, and the upper left one of a hole or weld table. With the
    /// title block in another corner, a parts list grows away from it, and a revision table makes room for it.
    Vec2 at{};
    int view = 0;  // Whose holes, bends, parts, welds or cuts are listed. Without one, all but the first two are those of the first file
    Vec2 origin{}; // The holes are measured from here, in the coordinates of the view
    std::vector<Revision> revisions;
    std::string source{}; // ID of the cable that a table of a harness shows
    double scale = 1.0;   // Of a cable laid flat
    /// Of a custom table. The first row is the header, and all rows have the same number of cells.
    std::vector<std::vector<std::string>> cells{};
    std::vector<TableColumn> columns{}; // Of a parts list. None for the usual ones
};

enum class SketchKind { Line,      // Through two or more points
                        Rectangle, // Two opposite corners
                        Circle,    // The middle and a point on it
                        Arc,       // The start, a point on it and the end
                        Cloud,     // Around what changed: two opposite corners
                        Tag };     // The revision in a triangle: its middle
enum class SketchStyle { Thin,
                         Thick,
                         Dashed,
                         Center };

/// A line or shape that the user drew on the sheet.
struct SheetSketch {
    int id = 0;
    int view = 0; // It moves with this view, and its points are in the coordinates of it. 0 for the sheet
    SketchKind kind = SketchKind::Line;
    std::vector<Vec2> points;
    SketchStyle style = SketchStyle::Thin;
    std::string text{}; // The revision of a cloud or a tag
};

/// A picture on the sheet.
struct SheetPicture {
    int id = 0;
    Vec2 at{}; // Lower left corner
    double width = 0.0;
    double height = 0.0;
    std::shared_ptr<const std::string> data{}; // A PNG or JPEG file in base64. Never null
};

/// A title block that the user drew in another program. It takes the place of the standard one in
/// the lower right corner of the frame. All places are in mm from its own lower left corner.
struct OwnTitleBlock {
    struct Stroke {
        Curve curve;
        bool thick = false;
    };
    /// "<TITLE>" and other names in angle brackets stand for what the drawing knows.
    struct Text {
        std::string text; // UTF-8, one line
        Vec2 at{};        // On the base line
        double height = 3.5;
        double angle = 0.0; // Radians
        Align align = Align::Left;
    };
    double width = 0.0;
    double height = 0.0;
    std::vector<Stroke> strokes;
    std::vector<Text> texts;
};

/// A symbol that the user drew. It consists of the same things as a title block of the user's own.
struct OwnSymbol {
    int id = 0;
    std::string name;
    std::shared_ptr<const OwnTitleBlock> shape{}; // Never null
};

/// A line that notes, balloons and symbols stick to. It is not on the paper.
struct MagneticLine {
    int id = 0;
    Vec2 from{};
    Vec2 to{};
    bool isEven = false; // What sticks to it has even distances, from one end to the other
    std::vector<int> items{};
};

/// Where on the sheet the title block is.
enum class BlockCorner { LowerRight,
                         LowerLeft,
                         UpperRight,
                         UpperLeft };

struct Sheet {
    int id = 0;
    std::string name;
    double width = 420.0;
    double height = 297.0;
    std::vector<View> views;
    std::vector<Dimension> dimensions;
    std::vector<Note> notes;
    std::vector<Symbol> symbols;
    std::vector<Table> tables;
    std::vector<CenterItem> centers;
    std::vector<SheetSketch> sketches;
    std::vector<SheetPicture> pictures;
    std::vector<MagneticLine> magnets{};
    std::shared_ptr<const OwnTitleBlock> block; // Null for the standard title block
    BlockCorner corner = BlockCorner::LowerRight;
    std::string revision{};  // Empty for that of the drawing
    bool isCounted = true;   // In "sheet 2 of 3"
    bool isPrinted = true;   // Also in the PDF file
    std::map<int, int> layers{}; // The items that are on a layer of the user's own, with its ID
};

/// What the user types into the title block. Empty fields take their value from the document.
struct TitleBlock {
    std::string title;
    std::string number;
    std::string author;
    std::string revision;
    std::string date;
    std::string tolerances{};                // The general ones, such as "X.X ±0.2; X.XX ±0.1"
    std::map<std::string, std::string> more; // For other names in the user's own title block
};

/// A part or an assembly that a drawing in a file of its own shows. A drawing inside a document has none
/// of these, and shows that document.
struct Source {
    int id = 0;       // Its bodies have the prefix SourcePrefix(id)
    std::string file; // The whole path, UTF-8 with "/"
};

struct Drawing {
    int nextId = 1;
    Projection projection = Projection::ThirdAngle;
    DimensionStandard standard = DimensionStandard::Asme;
    bool zones = false; // Letters and numbers along the border, to say where something is on the sheet
    TitleBlock titleBlock;
    std::vector<Sheet> sheets;
    /// One body of each part, in the order of the numbers in the parts list. Other parts come after them.
    std::vector<std::string> partOrder;
    std::vector<Source> sources{};
    Styles styles{};
    std::vector<OwnSymbol> symbols{};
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

/// The stretches that a view leaves out in one direction, in order and without overlaps.
[[nodiscard]] std::vector<ViewBreak> BreaksOf(const View& view, bool upright);
/// Leaves out the stretch between two places in a view. The larger distance decides whether the
/// break lines are upright. False when there is too little between them to leave out.
bool AddBreak(View& view, const Vec2& from, const Vec2& to);
/// The points around a break-out, close enough together to stand for its curve.
[[nodiscard]] std::vector<Vec2> OutlineOf(const BreakOut& breakOut);
[[nodiscard]] bool IsInside(const std::vector<Vec2>& outline, const Vec2& at);
/// Whether a break-out has a size and its outline does not cross itself.
[[nodiscard]] bool IsUsable(const BreakOut& breakOut);

// --- Finding things ---
/// The arrangement of the base view that a view was made from.
[[nodiscard]] int ArrangementOf(const Sheet& sheet, const View& view);
/// The source of the base view that a view was made from.
[[nodiscard]] int SourceOf(const Sheet& sheet, const View& view);
/// The bodies that the base view that a view was made from is limited to. Empty for all of them.
[[nodiscard]] const std::vector<std::string>& BodiesOf(const Sheet& sheet, const View& view);
/// What the IDs of bodies start with, so that the bodies of several files differ. Empty for 0, so that a
/// drawing can move from its document into a file of its own.
[[nodiscard]] std::string SourcePrefix(int source);
[[nodiscard]] const Source* FindSource(const Drawing& drawing, int id);
/// The ID of the source with this file, which is added when it is not there yet.
int AddSource(Drawing& drawing, const std::string& file);
/// Leaves out the sources that no view and no table shows.
void DropUnusedSources(Drawing& drawing);
[[nodiscard]] const View* FindView(const Sheet& sheet, int id);
[[nodiscard]] View* FindView(Sheet& sheet, int id);
[[nodiscard]] const Dimension* FindDimension(const Sheet& sheet, int id);
[[nodiscard]] Dimension* FindDimension(Sheet& sheet, int id);
[[nodiscard]] const Note* FindNote(const Sheet& sheet, int id);
[[nodiscard]] Note* FindNote(Sheet& sheet, int id);
[[nodiscard]] const Symbol* FindSymbol(const Sheet& sheet, int id);
[[nodiscard]] Symbol* FindSymbol(Sheet& sheet, int id);
[[nodiscard]] const Table* FindTable(const Sheet& sheet, int id);
[[nodiscard]] Table* FindTable(Sheet& sheet, int id);
[[nodiscard]] const CenterItem* FindCenter(const Sheet& sheet, int id);
[[nodiscard]] CenterItem* FindCenter(Sheet& sheet, int id);
[[nodiscard]] const SheetSketch* FindSketch(const Sheet& sheet, int id);
[[nodiscard]] SheetSketch* FindSketch(Sheet& sheet, int id);
[[nodiscard]] const SheetPicture* FindPicture(const Sheet& sheet, int id);
[[nodiscard]] SheetPicture* FindPicture(Sheet& sheet, int id);
[[nodiscard]] const MagneticLine* FindMagnet(const Sheet& sheet, int id);
[[nodiscard]] MagneticLine* FindMagnet(Sheet& sheet, int id);
[[nodiscard]] const OwnSymbol* FindOwnSymbol(const Drawing& drawing, int id);
/// Any of them.
[[nodiscard]] bool HasItem(const Sheet& sheet, int id);
/// The first letter that no section, detail or datum has. Views also leave out S, X and Z.
[[nodiscard]] std::string NextLetter(const Drawing& drawing, bool forDatum = false);
/// The names A to Y that drawings use, then AA, AB and so on. Without I, O and Q, which look like digits.
[[nodiscard]] std::string LetterAt(int index, bool forDatum = true);
/// What the newest revision table says last, or nothing.
[[nodiscard]] std::string LastRevision(const Drawing& drawing);
/// What the title block of this sheet says: its own revision, that of the drawing, or the last one in a table.
[[nodiscard]] std::string RevisionOf(const Drawing& drawing, const Sheet& sheet);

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
/// A datum without a letter gets the next free one.
int AddSymbol(Drawing& drawing, Sheet& sheet, Symbol symbol);
int AddTable(Drawing& drawing, Sheet& sheet, Table table);
int AddCenter(Drawing& drawing, Sheet& sheet, CenterItem center);
int AddSketch(Drawing& drawing, Sheet& sheet, SheetSketch sketch);
int AddPicture(Drawing& drawing, Sheet& sheet, SheetPicture picture);
int AddMagnet(Drawing& drawing, Sheet& sheet, MagneticLine line);
int AddOwnSymbol(Drawing& drawing, const std::string& name, OwnTitleBlock shape);
/// The lines and the free notes of a sheet that lie between these corners, as a symbol. Nothing when there are none.
[[nodiscard]] std::optional<OwnTitleBlock> ShapeFrom(const Sheet& sheet, const Vec2& corner, const Vec2& other, const Styles& styles);

/// The magnetic line that is closest to this place, within `reach` mm. 0 without one.
[[nodiscard]] int MagnetAt(const Sheet& sheet, const Vec2& at, double reach);
/// Lets a note or a symbol stick to this line, and to no other one. 0 takes it off.
void StickTo(Sheet& sheet, int item, int magnet);
/// Puts what sticks to the lines back onto them.
void PutOnMagnets(Sheet& sheet);
/// Changes the paper. Views stay around the middle and tables at their corner of the sheet.
void ResizeSheet(Sheet& sheet, double width, double height);
/// Removes a view or another item. A view takes everything along that depends on it.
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
/// A view of the model from that side of `parent`, for AddView. Isometric views have no hidden lines.
[[nodiscard]] View ProjectedFrom(const View& parent, const Placement& placement);

} // namespace spark3d::drawing
