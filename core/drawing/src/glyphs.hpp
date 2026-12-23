#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::drawing {

/// Signs of ASME Y14.5 and ISO 1101 that no usual font has. Painter::Text draws them from lines, so
/// they look the same on the screen, in a PDF and in a DXF file.
namespace sign {
inline constexpr char32_t kCounterbore = 0x2334;
inline constexpr char32_t kCountersink = 0x2335;
inline constexpr char32_t kDepth = 0x21A7;
inline constexpr char32_t kSquare = 0x25A1;
inline constexpr char32_t kConicalTaper = 0x2332;
inline constexpr char32_t kSlope = 0x2333;
inline constexpr char32_t kDynamicProfile = 0x25B3; // A triangle
inline constexpr char32_t kTranslation = 0x25B7;    // A triangle that points to the right
inline constexpr char32_t kCircledA = 0x24B6;       // The other letters follow it
// Unicode does not have these, so they are in its private range.
inline constexpr char32_t kStatistical = 0xE001;
inline constexpr char32_t kContinuous = 0xE002;
inline constexpr char32_t kSpotface = 0xE003;
} // namespace sign

/// A stretch of usual letters, or one of the signs above.
struct TextPiece {
    std::string text;
    char32_t sign = 0;
};
[[nodiscard]] std::vector<TextPiece> SplitText(std::string_view text);

/// Puts the signs in place of what is typed for them: "(M)", "(L)" and other letters in a circle,
/// "(ST)", "(CF)", "(SF)", "(CB)" for a counterbore, "(CS)" for a countersink, "(DEEP)", "(SQ)",
/// "(DP)" for a dynamic profile and "(TR)" for translation.
[[nodiscard]] std::string WithSigns(const std::string& text);

/// For a text of this height.
[[nodiscard]] double SignWidth(char32_t sign, double height);

} // namespace spark3d::drawing
