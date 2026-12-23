#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::drawing {

// --- The user's own title block ---

struct ReadTitleBlock {
    OwnTitleBlock block;
    int leftOut = 0; // Things in the file that a title block can't show, such as pictures
};
/// Reads the lines, circles, arcs and texts of a DXF file as a title block.
[[nodiscard]] kernel::Result<ReadTitleBlock> ReadTitleBlockDxf(const std::filesystem::path& path);
/// Writes a title block, or the standard one for null, so that the user can change it in another
/// program and read it again.
[[nodiscard]] kernel::Result<bool> WriteTitleBlockDxf(const OwnTitleBlock* block, const std::filesystem::path& path);
/// Whether the title block leaves enough of the sheet free for views.
[[nodiscard]] bool Fits(const OwnTitleBlock& block, const Sheet& sheet);
/// The names in angle brackets for which the drawing has no value of its own, such as "COMPANY".
[[nodiscard]] std::vector<std::string> ExtraFields(const OwnTitleBlock& block);

/// Gives all sheets this title block, or the standard one for null. A parts list that stands on the
/// title block goes on standing on it.
void SetTitleBlock(Drawing& drawing, const std::shared_ptr<const OwnTitleBlock>& block);

/// Moves the title block of the sheet. Its parts list goes along, and the other tables make room.
void SetCorner(Sheet& sheet, BlockCorner corner);

// --- Templates ---

/// What a sheet has in common with others like it: the paper, the projection, the title block, the
/// notes that point at nothing, and the tables of parts and revisions. Leaves out what was typed into
/// the title block, because it may name a person and a template is passed on.
[[nodiscard]] Drawing MakeTemplate(const Drawing& drawing, const Sheet& sheet);
/// Gives `sheet` the paper, the notes and the tables of a template, and the whole drawing its
/// projection and title block. Views and everything else stay.
void UseTemplate(Drawing& drawing, Sheet& sheet, const Drawing& from, const CenterOf& centerOf);
/// Changes the projection of all sheets. Views stay about where they are.
void SetProjection(Drawing& drawing, Projection projection, const CenterOf& centerOf);

[[nodiscard]] kernel::Result<bool> WriteTemplate(const Drawing& from, const std::filesystem::path& path);
[[nodiscard]] kernel::Result<Drawing> ReadTemplate(const std::filesystem::path& path);

} // namespace spark3d::drawing
