#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::drawing {

/// The kinds of lines on a sheet, after ISO 128.
enum class Pen { Outline,
                 Tangent,
                 Hidden,
                 Center,
                 Thin, // Dimensions, notes and hatching
                 Cut,  // Ends of a cutting line
                 Frame };

struct PenStyle {
    const char* name;            // Layer in a DXF file
    double width;                // mm
    std::vector<double> pattern; // Lengths of dashes and gaps in mm. Empty for a solid line
};
[[nodiscard]] const PenStyle& StyleOf(Pen pen);

/// Everything on a sheet belongs to a view, dimension or note, or to nothing (0).
struct Stroke {
    int owner = 0;
    Pen pen = Pen::Thin;
    Curve curve;
};

enum class Align { Left,
                   Center,
                   Right };

struct Label {
    int owner = 0;
    std::string text;    // UTF-8, one line
    Vec2 at{};           // On the base line
    double height = 3.5; // Of a capital letter
    double angle = 0.0;  // Radians
    Align align = Align::Left;
    bool bold = false;
};

/// A filled shape, such as the head of an arrow.
struct Fill {
    int owner = 0;
    std::vector<Vec2> points;
};

/// Everything that is on a sheet, in mm from its lower left corner. The screen, the PDF and the
/// DXF file all show exactly this.
struct SheetGraphics {
    double width = 0.0;
    double height = 0.0;
    std::vector<Stroke> strokes;
    std::vector<Label> labels;
    std::vector<Fill> fills;
    std::vector<int> lost;           // Dimensions whose edges are gone
    std::vector<std::string> errors; // Views that could not be drawn
};

/// What the document knows, for the title block.
struct DocumentInfo {
    std::string title;
    std::string material;
    std::string date;
};

inline constexpr double kTextHeight = 3.5;
inline constexpr double kTitleBlockHeight = 40.0;
inline constexpr double kFrameMargin = 10.0;

/// `sheet` is an index into drawing.sheets.
[[nodiscard]] SheetGraphics Compose(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info);

/// Lower left and upper right corner of the title block.
[[nodiscard]] std::array<Vec2, 2> TitleBlockArea(const Sheet& sheet);
/// The scale that the title block names: that of the first base view.
[[nodiscard]] double MainScale(const Sheet& sheet);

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
[[nodiscard]] double SuggestScale(const Sheet& sheet, const Model& model, const Frame& frame, bool withNeighbours);
/// The middle of the part of the sheet that is free for views.
[[nodiscard]] Vec2 FreeCenter(const Sheet& sheet);
/// A usual scale of about twice that of the parent, for a detail view.
[[nodiscard]] double DetailScale(double parentScale);

} // namespace spark3d::drawing
