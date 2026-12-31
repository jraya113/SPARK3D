#pragma once

#include <string>
#include <string_view>

/// The words of texts in DXF files, without the signs that format them (private to core/io).
namespace spark3d::io::detail {

/// Of a TEXT or an ATTRIB, with "%%c" for a diameter
[[nodiscard]] std::string WordsOfText(std::string_view raw);
/// Of an MTEXT, with "\P" for a new line and "\H2.5;" for another height
[[nodiscard]] std::string WordsOfLongText(std::string_view raw);

} // namespace spark3d::io::detail
