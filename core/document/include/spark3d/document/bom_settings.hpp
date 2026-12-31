#pragma once

#include "spark3d/document/bill_of_materials.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The record of a session that holds what the user changed in the bill of materials.
inline constexpr std::string_view kBomRecord = "bom";

/// How the bill of materials counts a part. Saved as numbers: append only.
enum class BomStructure {
    Normal,
    Phantom,     // Only holds its parts together: they stand one level higher in its place
    Reference,   // Shown in the model, but not a part of the product. Neither counted nor weighed
    Purchased,   // Bought as a whole: "Parts only" does not look inside
    Inseparable, // Cannot be taken apart, such as a weldment. Also counted as a whole
};

struct BomPart {
    BomStructure structure = BomStructure::Normal;
    /// By the name of the column. Those of the program start with #.
    std::map<std::string, std::string> cells;

    bool operator==(const BomPart&) const = default;
};

inline constexpr char kPartNumberCell[] = "#partNumber";
inline constexpr char kDescriptionCell[] = "#description";
inline constexpr char kRevisionCell[] = "#revision";
inline constexpr char kMassCell[] = "#mass"; // Of one piece, see MassKgIn. For what the solid does not weigh, such as a battery

struct BomSettings {
    std::vector<std::string> columns;            // That the user added
    std::map<std::string, BomPart> parts;        // By BomKey
    std::map<std::string, std::string> items;    // The numbers that the user gave, by BomRow::path

    [[nodiscard]] BomStructure StructureOf(const BomLine& line) const;
    /// What the user typed here, or else the property of the part with this name.
    [[nodiscard]] std::string Cell(const BomLine& line, const std::string& column) const;
    /// An empty text brings the usual one back.
    void SetCell(const BomLine& line, const std::string& column, const std::string& text);
    void SetStructure(const BomLine& line, BomStructure structure);

    bool operator==(const BomSettings&) const = default;
};

/// The same for every copy of a part, also after the document has moved to another folder.
[[nodiscard]] std::string BomKey(const BomLine& line);

/// An unreadable record counts as empty.
[[nodiscard]] BomSettings ReadBomSettings(const ICommandSession& session);
/// One step for Undo.
CommandResult StoreBomSettings(ICommandSession& session, const BomSettings& settings);

struct BomRow {
    std::string item; // "2", or "2.1" on the second level
    std::string path; // Tells the row apart, for BomSettings::items
    BomLine line;     // Its children are in `children`
    BomStructure structure = BomStructure::Normal;
    std::vector<BomRow> children;
};

enum class BomView {
    Structured,
    PartsOnly,
    Model, // Everything that is placed, whatever its structure. The rows have no items
};

/// The rows of a view in the order of their items. Rows without a number of their own get the free ones.
[[nodiscard]] std::vector<BomRow> BomRows(const std::vector<BomLine>& lines, const BomSettings& settings, BomView view);

/// Gives the rows the numbers 1, 2, 3 and so on, level by level.
void NumberInOrder(BomSettings& settings, const std::vector<BomRow>& rows);

/// Without what is only there for reference.
[[nodiscard]] double TotalMassKg(const std::vector<BomRow>& rows);

} // namespace spark3d::document
