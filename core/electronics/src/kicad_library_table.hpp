#pragma once

#include "spark3d/electronics/kicad_libraries.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// A line of KiCad's list of libraries, and where it is in the text
struct LibraryRow {
    std::string name;
    std::string type; // "Table" for a line that names another list
    std::string uri;
    std::size_t begin = 0;
    std::size_t end = 0; // Behind its last bracket
};

struct LibraryTable {
    std::vector<LibraryRow> rows;
    std::size_t end = 0; // The last bracket of the list
};

/// Nothing when the text is no whole list of this kind.
[[nodiscard]] std::optional<LibraryTable> ReadLibraryTable(std::string_view text, KicadLibraryKind kind);

/// One line of a list
[[nodiscard]] std::string LibraryLine(std::string_view name, std::string_view type, std::string_view uri, std::string_view description);

/// A whole list with these lines
[[nodiscard]] std::string LibraryTableText(KicadLibraryKind kind, const std::vector<std::string>& lines);

/// The name of the file that holds the list
[[nodiscard]] const char* LibraryTableName(KicadLibraryKind kind);

} // namespace spark3d::electronics
