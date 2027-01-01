#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::drawing {

/// Everything on a sheet belongs to a view, dimension or other item, or to nothing (0).
struct Stroke {
    int owner = 0;
    Pen pen = Pen::Thin;
    Curve curve;
    bool extension = false; // From the part to the line of a dimension
    int layer = 0;          // One of the user's own
};

struct Label {
    int owner = 0;
    std::string text;    // UTF-8, one line
    Vec2 at{};           // On the base line
    double height = 3.5; // Of a capital letter
    double angle = 0.0;  // Radians
    Align align = Align::Left;
    bool bold = false;
    bool italic = false;
    std::string font{}; // Empty for Arial
    int layer = 0;
};

/// A filled shape, such as the head of an arrow.
struct Fill {
    int owner = 0;
    std::vector<Vec2> points;
    int layer = 0;
};

/// The space that a table takes up.
struct Area {
    int owner = 0;
    Vec2 low{};
    Vec2 high{};
};

/// A magnetic line. Only the screen shows it.
struct GuideLine {
    int owner = 0;
    Vec2 from{};
    Vec2 to{};
};

/// A picture that lies below everything else. It has either pixels or a file.
struct PictureArea {
    int owner = 0;
    Vec2 low{};
    Vec2 high{};
    std::shared_ptr<const Raster> pixels;
    std::shared_ptr<const std::string> file; // PNG or JPEG in base64
};

/// Everything that is on a sheet, in mm from its lower left corner. The screen, the PDF and the
/// DXF file all show exactly this, but a DXF file has no pictures.
struct SheetGraphics {
    double width = 0.0;
    double height = 0.0;
    std::vector<Stroke> strokes;
    std::vector<Label> labels;
    std::vector<Fill> fills;
    std::vector<Area> areas;
    std::vector<PictureArea> pictures;
    std::vector<GuideLine> guides;
    std::vector<int> lost;           // Dimensions whose edges are gone, and balloons without a part
    Styles styles{};                 // Say how the lines and texts look
    bool pending = false; // The model is still working out a view of this sheet.
    std::vector<std::string> errors; // Views that could not be drawn
};

/// A line of the parts list. Equal bodies share one.
struct Part {
    std::vector<std::string> bodies;
    std::string number;
    std::string name;
    std::string material;
    int count = 0;      // 0 when it is the number of bodies
    std::string item{}; // Its number, when that is not its place in the list
    std::map<std::string, std::string> values{}; // What else a parts list can show, by the key of its column
    double mass = 0.0;  // Of one of them, in kg. 0 when it is not known
};

/// A cable as a drawing shows it: laid flat, in mm of the model.
struct HarnessSheet {
    struct Run {
        Vec2 from{};
        Vec2 to{};
        double length = 0.0;
        double diameter = 0.0;
        int wires = 0;
    };
    struct End {
        std::string name; // "J1"
        std::string type; // "Connector 2 x 3, 2.54 mm", or empty for loose wires
        Vec2 at{};
        Vec2 out{1.0, 0.0};
    };
    struct Wire {
        std::string name;
        std::string from; // "J1.2"
        std::string to;
        std::string size;
        std::string color;
        std::string signal;
        double length = 0.0;
    };
    struct Pin {
        std::string connector;
        std::string pin;
        std::string wires; // Empty for a free one
        std::string signal;
    };
    std::string id;
    std::string name;
    std::vector<Run> runs{};
    std::vector<End> ends{};
    std::vector<Wire> wires{};
    std::vector<Pin> pins{};
    std::string problem{}; // Why it cannot be laid flat
};

/// A line of the cut list: pieces that are the same.
struct CutPart {
    std::string name; // "SHS 60x60x4"
    int quantity = 1;
    double length = 0.0;                         // In mm. 0 for plates and fittings
    std::optional<std::array<double, 2>> angles; // How far the ends are off a square cut, in degrees
    double mass = 0.0;                           // Of one of them, in kg. 0 when it is not known
    std::vector<std::string> bodies{};
};

/// What one of the files of a drawing knows, see Source.
struct SourceInfo {
    std::vector<Part> parts{};
    double density = 0.0;
    std::vector<std::vector<std::string>> versions{};
    std::vector<CutPart> cuts{};
    std::map<std::string, double> weldDensities{};
};

/// What the document knows, for the title block and the parts list.
struct DocumentInfo {
    std::string title;
    std::string material;
    std::string date;
    std::vector<Part> parts{};
    double density = 0.0; // Of the welds, in kg/m3. 0 when it is not known
    std::map<std::string, double> weldDensities{}; // Of the bodies that are welds, where it is another one
    double unit = 1.0;    // Millimeters in the unit of the dimensions and tables
    DimensionStandard standard = DimensionStandard::Asme; // Comes from the drawing
    std::string tolerances{};                             // The general tolerance of the model, as TitleBlock has it
    std::vector<HarnessSheet> harnesses{};
    std::vector<std::vector<std::string>> versions{};     // The sizes of the part. The first row has the headings
    std::vector<CutPart> cuts{};
    /// The properties of the document by their names in capital letters, such as "PART NUMBER". A title block can
    /// have each of them in angle brackets, and the title, the number, the author and the revision come from here
    /// unless the drawing has its own.
    std::map<std::string, std::string> properties{};
    std::map<int, SourceInfo> sources{}; // Of a drawing in a file of its own. Its parts and density are here
};

/// The same with the parts and the density of one source, or of the first one when `source` is empty.
/// Nothing changes for a drawing inside a document.
[[nodiscard]] DocumentInfo InfoOf(DocumentInfo info, std::optional<int> source);
/// The same for what a view shows, which can be only some of the bodies, see View::bodies.
[[nodiscard]] DocumentInfo InfoOf(DocumentInfo info, const Sheet& sheet, const View& view);
/// Leaves out the parts that have none of these bodies, unless the list is empty, and counts the others again.
/// All of them keep their numbers. For the parts in the order in which the drawing numbers them.
void KeepBodies(DocumentInfo& info, const std::vector<std::string>& bodies);
/// "850 g" or "12.5 kg", or nothing when it is not known.
[[nodiscard]] std::string MassText(double kilograms);

/// Gives all IDs the prefix of the source, so that they differ from those of the other files.
void SetSource(int source, std::vector<ModelBody>& bodies, std::vector<Arrangement>& arrangements, std::vector<FlatSheet>& flats);
void SetSource(int source, DocumentInfo& info);

inline constexpr double kTextHeight = 3.5;
inline constexpr double kFrameMargin = 10.0;

/// `sheet` is an index into drawing.sheets.
[[nodiscard]] SheetGraphics Compose(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info);

/// An annotation of the model in its own plane, as if that were a sheet. Texts have their usual size on
/// it: a point (u, v) of the sheet is at (u * right + v * up) * textHeight / kTextHeight in the model.
/// `lost` names the annotation when its plane cannot show it.
[[nodiscard]] SheetGraphics DrawAnnotation(const ModelAnnotation& annotation);
/// How long a distance, a radius or an angle looks in the plane of the annotation, in mm of the model or
/// degrees. Nothing when the plane cannot show it.
[[nodiscard]] std::optional<double> ShownValue(const ModelAnnotation& annotation);
/// Whether a view with annotations shows this one: it must face the viewer.
[[nodiscard]] bool FacesView(const ModelAnnotation& annotation, const View& view);

/// The user's own title block of this sheet, or null. A sheet that is too small for it gets the
/// standard one.
[[nodiscard]] const OwnTitleBlock* BlockOf(const Sheet& sheet);
/// Lower left and upper right corner of the title block.
[[nodiscard]] std::array<Vec2, 2> TitleBlockArea(const Sheet& sheet);
/// With the general notes that ASME drawings have beside it.
[[nodiscard]] std::array<Vec2, 2> TitleBlockAndNotesArea(const Drawing& drawing, const Sheet& sheet);
/// The same corners of what is left above or below the title block.
[[nodiscard]] std::array<Vec2, 2> FreeArea(const Sheet& sheet);
/// The scale that the title block names: that of the first base view, or else of a cable.
[[nodiscard]] double MainScale(const Sheet& sheet);

/// Where a new table of this kind goes: a parts list at the title block, a revision table in the
/// upper right corner of the frame, or the lower right one when the title block is at the top.
[[nodiscard]] Vec2 TablePlace(const Sheet& sheet, TableKind kind);

/// Adds the cable `source` laid flat, its wire list and its connector table to the sheet, as far as they are
/// wanted, from the upper left corner of the frame down. A scale of 0 takes the largest usual one that
/// leaves room for the tables. Returns the IDs.
std::vector<int> PlaceHarness(Drawing& drawing, Sheet& sheet, const DocumentInfo& info, const std::string& source,
                              const std::vector<TableKind>& kinds, double scale);

/// A line of a hole table. Holes of the same size have the same letter.
struct HoleRow {
    std::string tag;
    Vec2 at{};       // In the view
    Vec2 distance{}; // From the origin of the table
    std::string size;
};
[[nodiscard]] std::vector<HoleRow> HoleRows(const std::vector<Hole>& holes, const Vec2& origin, double unit = 1.0,
                                            DimensionStandard standard = DimensionStandard::Asme);

/// The width of a line of text, for a font with the proportions of Helvetica or Arial.
[[nodiscard]] double TextWidth(std::string_view text, double height, bool bold = false);
/// The size of the font that has capital letters of this height.
[[nodiscard]] constexpr double FontSize(double capitalHeight) { return capitalHeight / 0.716; }

/// Adds a view with its middle at `center`, or as near to it as its parent allows. Returns the ID.
int PlaceView(Drawing& drawing, Sheet& sheet, const Model& model, View view, const Vec2& center);

/// Adds `front`, the views above (or below) and beside it, and an isometric one, spread over the
/// sheet. A scale of 0 takes the largest usual one that fits. Fails without a body, or when the
/// model is too large for the sheet.
[[nodiscard]] kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model, View front);
/// The same with the front of the model and hidden lines.
[[nodiscard]] kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model);

/// The largest usual scale at which a view of this frame fits next to its neighbours.
[[nodiscard]] double SuggestScale(const Sheet& sheet, const Model& model, const View& base, bool withNeighbours);
/// The middle of the part of the sheet that is free for views.
[[nodiscard]] Vec2 FreeCenter(const Sheet& sheet);
/// The place nearest to it where `view` does not lie on another view. That middle when there is none.
/// `taken` is what else is on the sheet, see TakenAreas.
[[nodiscard]] Vec2 FreeCenter(const Sheet& sheet, const Model& model, const View& view, const std::vector<Area>& taken = {});
/// Around everything on the sheet that belongs to it: views, sizes, notes, symbols and tables.
[[nodiscard]] std::vector<Area> TakenAreas(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info);
/// Whether these new views lie in the frame, and not on the title block, on each other or on what is taken.
[[nodiscard]] bool HaveRoom(const Sheet& sheet, const Model& model, const std::vector<int>& views, const std::vector<Area>& taken);
/// The largest usual scale up to `wanted` that has room. `wanted` when a tenth of it is still too large.
[[nodiscard]] double ScaleWithRoom(double wanted, const std::function<bool(double)>& hasRoom);
/// Moves a new table from its usual place to the nearest free one. It stays when there is none.
void MoveToFreePlace(Drawing& drawing, std::size_t sheet, int table, const Model& model, const DocumentInfo& info);
/// A usual scale of about twice that of the parent, for a detail view.
[[nodiscard]] double DetailScale(double parentScale);

} // namespace spark3d::drawing
