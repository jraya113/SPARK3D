#pragma once

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include "vec.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::drawing {

/// Puts lines on a sheet for one owner.
class Painter {
public:
    /// Arrows and texts are those of `look`.
    Painter(SheetGraphics& out, int owner, const DimensionStyle& look = {})
        : out_(out),
          owner_(owner),
          look_(look),
          font_(look.font) {}
    /// Texts from now on have this font.
    void SetFont(const TextStyle& style) {
        font_ = style.font;
        isBold_ = style.isBold;
        isItalic_ = style.isItalic;
    }
    [[nodiscard]] const DimensionStyle& Look() const { return look_; }

    void Draw(Pen pen, Curve curve) { out_.strokes.push_back({owner_, pen, std::move(curve)}); }
    /// A line from the part to a dimension
    void Extension(const Vec2& from, const Vec2& to) {
        if (detail::Distance(from, to) > 1.0e-6) {
            out_.strokes.push_back({owner_, Pen::Thin, drawing::Line(from, to), true});
        }
    }
    void Line(Pen pen, const Vec2& from, const Vec2& to) {
        if (detail::Distance(from, to) > 1.0e-6) {
            Draw(pen, drawing::Line(from, to));
        }
    }
    void Box(Pen pen, const Vec2& low, const Vec2& high) {
        Line(pen, low, {high.u, low.v});
        Line(pen, {high.u, low.v}, high);
        Line(pen, high, {low.u, high.v});
        Line(pen, {low.u, high.v}, low);
    }
    /// The end of a line whose tip is at `tip` and that points along `way`. A length of 0 is that of the style.
    void Arrow(const Vec2& tip, const Vec2& way, double length = 0.0);
    /// Signs that fonts do not have are drawn, see glyphs.hpp.
    void Text(const std::string& text, const Vec2& at, double height, Align align = Align::Left, double angle = 0.0,
              bool bold = false);

    void Shape(std::vector<Vec2> points) { out_.fills.push_back({owner_, std::move(points)}); }
    /// An arrow from a text or sign to `tip`. It leaves from the side of the box that is nearer, with
    /// a short level piece.
    /// Returns the bend between the two.
    Vec2 Leader(const Vec2& tip, const Vec2& left, const Vec2& right) {
        const bool fromLeft = tip.u < 0.5 * (left.u + right.u);
        const Vec2 start = fromLeft ? left : right;
        const Vec2 shoulder{start.u + (fromLeft ? -4.0 : 4.0), start.v};
        Line(Pen::Thin, start, shoulder);
        Line(Pen::Thin, shoulder, tip);
        Arrow(tip, detail::Unit(detail::Sub(tip, shoulder)));
        return shoulder;
    }

private:
    SheetGraphics& out_;
    int owner_;
    DimensionStyle look_;
    std::string font_;
    bool isBold_ = false;
    bool isItalic_ = false;
};

/// Draws the frame of a sheet and its title block.
void DrawTitleBlock(const Drawing& drawing, std::size_t index, const DocumentInfo& info, SheetGraphics& out);
/// A title block alone, or the standard one for null, with the names in angle brackets in place of
/// their values.
[[nodiscard]] SheetGraphics PlainTitleBlock(const OwnTitleBlock* block);
/// Draws a sign with its arrow. `info` numbers the parts for balloons.
void DrawSymbol(const View& view, const Symbol& symbol, const DocumentInfo& info, SheetGraphics& out);
/// Draws a symbol of the user's own. The names in its texts that nobody gave a value stand for what the title block knows.
void DrawOwnSymbol(const Drawing& drawing, std::size_t index, const View* view, const Symbol& symbol, const DocumentInfo& info, SheetGraphics& out);
/// Draws a sign other than a balloon. All places are on the sheet.
void DrawSign(Painter& paint, const Vec2& tip, const Vec2& at, const Sign& sign, double unit, DimensionStandard standard);
/// Cuts lines of dimensions where they run through the texts of others.
void ClearTexts(const Sheet& sheet, SheetGraphics& out);
/// Draws a dimension between places on the sheet, with its text at `text`.
void DrawSize(Painter& paint, const Dimension& dimension, double value, const std::vector<AnchorPlace>& places, const Vec2& text);
/// ASME: half the width and height of the text of a dimension, with the box of an exact size.
[[nodiscard]] Vec2 HalfOfText(const Dimension& dimension, double value);
/// `at` is the left end of the first line. The arrow points to `tip`.
void DrawText(Painter& paint, const std::string& text, double height, const Vec2& at, const std::optional<Vec2>& tip);
/// Draws a center mark or center line that the user placed.
void DrawCenter(const View& view, const ViewGeometry& geometry, const CenterItem& item, SheetGraphics& out);
/// Draws the center marks and center lines that the view has by itself.
void DrawCenters(const View& view, const ViewGeometry& geometry, SheetGraphics& out);
/// The lines of a sketch through these points. Empty for clouds and revision marks.
[[nodiscard]] std::vector<Curve> CurvesOf(SketchKind kind, const std::vector<Vec2>& points);
/// `view` is the one that the sketch belongs to, or null.
void DrawSketch(const View* view, const SheetSketch& sketch, SheetGraphics& out);
/// Writes at each bend of a flat pattern how it is folded, or its number in a bend table.
void DrawBendNotes(const View& view, const ViewGeometry& geometry, const DocumentInfo& info, bool numbers, SheetGraphics& out);
/// Text never stands on its head: it can be read from below or from the right.
[[nodiscard]] double Readable(double angle);

/// Draws what is annotated on the model into a view that faces it, for the owner of `paint`.
/// They follow the standard of the drawing.
void DrawAnnotations(const std::vector<ModelAnnotation>& annotations, const View& view, DimensionStandard standard, SheetGraphics& out);
/// `geometry` is that of the view of a hole table, or null.
void DrawTable(const Sheet& sheet, const Table& table, const ViewGeometry* geometry, const DocumentInfo& info,
               const std::vector<ModelAnnotation>& annotations, SheetGraphics& out);

inline bool IsRight(BlockCorner corner) { return corner == BlockCorner::LowerRight || corner == BlockCorner::UpperRight; }
inline bool IsUpper(BlockCorner corner) { return corner == BlockCorner::UpperRight || corner == BlockCorner::UpperLeft; }

/// Draws rows of text with lines around them. Each row has as many cells as the header. `corner` is where
/// the title block of the sheet is.
void DrawCells(Painter& paint, const Table& table, const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows, SheetGraphics& out,
               BlockCorner corner = BlockCorner::LowerRight);
/// Draws the cable of a table that belongs to a harness, or its lists.
void DrawHarness(Painter& paint, const Table& table, const DocumentInfo& info, SheetGraphics& out);

} // namespace spark3d::drawing
