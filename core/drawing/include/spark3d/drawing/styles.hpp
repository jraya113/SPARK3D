#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// How lines, texts and dimensions look on the sheets of a drawing

namespace spark3d::drawing {

/// The kinds of lines on a sheet, after ISO 128. Each one is a layer of its own.
enum class Pen { Outline,
                 Tangent,
                 Hidden,
                 Center,
                 Thin, // Dimensions, notes and hatching
                 Cut,  // Ends of a cutting line
                 Frame,
                 Phantom, // Another position of a moving part
                 Text };  // No lines, but all texts
inline constexpr std::array kPens{Pen::Outline, Pen::Tangent, Pen::Hidden, Pen::Center, Pen::Thin, Pen::Cut, Pen::Frame, Pen::Phantom, Pen::Text};

struct PenStyle {
    const char* name;            // Layer in a DXF file
    double width;                // mm
    std::vector<double> pattern; // Lengths of dashes and gaps in mm. Empty for a solid line
};
/// The usual look of a kind of line.
[[nodiscard]] const PenStyle& StyleOf(Pen pen);

struct Color {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    bool operator==(const Color&) const = default;
};

enum class LinePattern { Usual, // As lines of this kind have it
                         Solid,
                         Dashed,
                         Dotted,
                         Center,
                         Phantom };

/// What a layer changes about its lines. Without anything set they look as usual.
struct LayerLook {
    std::optional<Color> color{};
    double width = 0.0; // mm. 0 for the usual one
    LinePattern pattern = LinePattern::Usual;
    bool isShown = true; // On the screen, on paper and in files
    bool operator==(const LayerLook&) const = default;
};

/// A layer of the user's own. Items are put on it one by one.
struct Layer {
    int id = 0;
    std::string name;
    LayerLook look{};
    bool operator==(const Layer&) const = default;
};

/// The fonts that a style can have, with their files for CAD programs.
struct FontName {
    const char* name;
    const char* file;
};
inline constexpr std::array kFonts{FontName{"Arial", "arial.ttf"}, FontName{"Calibri", "calibri.ttf"}, FontName{"Century Gothic", "gothic.ttf"},
                                   FontName{"Consolas", "consola.ttf"}, FontName{"Courier New", "cour.ttf"}, FontName{"Segoe UI", "segoeui.ttf"},
                                   FontName{"Tahoma", "tahoma.ttf"}, FontName{"Times New Roman", "times.ttf"}, FontName{"Verdana", "verdana.ttf"}};

struct TextStyle {
    int id = 1;
    std::string name = "Standard";
    std::string font = "Arial"; // One of kFonts
    double height = 3.5;        // Of a capital letter, in mm
    bool isBold = false;
    bool isItalic = false;
    bool operator==(const TextStyle&) const = default;
};

enum class ArrowHead { Filled,
                       Open,  // Two lines
                       Dot,
                       Slash }; // A short slanted line, as in building plans

/// Where the text of a dimension is.
enum class TextPlace { Standard, // In the line for ASME, above it for ISO
                       Above,
                       InLine };

struct DimensionStyle {
    int id = 1;
    std::string name = "Standard";
    std::string font = "Arial";
    double height = 3.5; // Of the text, in mm
    ArrowHead head = ArrowHead::Filled;
    double arrow = 3.0;     // Length of an arrow head
    double gap = 1.0;       // Between the part and an extension line
    double overshoot = 1.5; // Of an extension line past the arrow
    TextPlace place = TextPlace::Standard;
    int decimals = 2;          // Of a new dimension
    bool hasOtherUnit = false; // Also in inches or millimeters, in square brackets
    bool operator==(const DimensionStyle&) const = default;
};

struct Styles {
    std::map<Pen, LayerLook> pens{}; // Only what is not as usual
    std::vector<Layer> layers{};
    /// The first of each is for everything that has no style of its own. There is always one.
    std::vector<DimensionStyle> dimensions{DimensionStyle{}};
    std::vector<TextStyle> texts{TextStyle{}};
    bool clearsTexts = true; // Lines of dimensions leave a gap around the texts of others
    bool operator==(const Styles&) const = default;
};

/// 0 and an ID that is gone give the first one.
[[nodiscard]] const DimensionStyle& DimensionStyleOf(const Styles& styles, int id);
[[nodiscard]] const TextStyle& TextStyleOf(const Styles& styles, int id);
[[nodiscard]] const Layer* FindLayer(const Styles& styles, int id);
/// An ID that no style and no layer has yet.
[[nodiscard]] int NextStyleId(const Styles& styles);
/// The name with a number behind it when another of these has it already.
[[nodiscard]] std::string FreeStyleName(const std::vector<std::string>& taken, const std::string& wanted);

/// How something is drawn, with nothing left open but the color.
struct LineLook {
    double width = 0.0;
    std::vector<double> pattern{};
    std::optional<Color> color{};
    bool isShown = true;
};
/// `layer` is one of the user's own, or 0.
[[nodiscard]] LineLook LookOf(const Styles& styles, Pen pen, int layer);

} // namespace spark3d::drawing
