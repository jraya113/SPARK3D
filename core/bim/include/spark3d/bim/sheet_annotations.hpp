#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spark3d::bim {

struct SheetAnnotationNote {
    std::string id;
    std::string sheetNo;
    double x = 120.0;
    double y = 120.0;
    std::string text;
    std::string colorHex = "#0f172a";
    double fontSizePx = 12.0;
    bool hasLeader = false;
    double leaderToX = 0.0;
    double leaderToY = 0.0;
};

struct TagPositionOverride {
    std::string sheetNo;
    std::string tagId;
    double offsetX = 0.0;
    double offsetY = 0.0;
};

/// Pure C++20 persistent 2D sheet annotation & tag-override store (zero Qt).
/// Enables non-destructive text notes, leader callouts, and dragged tag positions on CD sheets.
class SheetAnnotationStore {
public:
    void AddNote(const SheetAnnotationNote& note);
    bool RemoveNote(const std::string& id);
    [[nodiscard]] std::vector<SheetAnnotationNote> NotesForSheet(const std::string& sheetNo) const;
    [[nodiscard]] const std::vector<SheetAnnotationNote>& AllNotes() const noexcept { return notes_; }

    void SetTagOffset(const std::string& sheetNo, const std::string& tagId, double offsetX, double offsetY);
    [[nodiscard]] std::optional<TagPositionOverride> GetTagOffset(
        const std::string& sheetNo,
        const std::string& tagId) const;

    /// Injects `<g id="user-annotations">` directly before `</svg>` in `baseSvg`.
    [[nodiscard]] std::string ApplyToSvg(const std::string& baseSvg, const std::string& sheetNo) const;

    [[nodiscard]] std::string ToJson() const;
    [[nodiscard]] static Result<SheetAnnotationStore> FromJson(const std::string& jsonText);
    [[nodiscard]] Result<bool> SaveFile(const std::filesystem::path& path) const;
    [[nodiscard]] static Result<SheetAnnotationStore> LoadFile(const std::filesystem::path& path);

private:
    std::vector<SheetAnnotationNote> notes_;
    std::map<std::string, TagPositionOverride> tagOffsets_; // key: sheetNo + "::" + tagId
};

} // namespace spark3d::bim
