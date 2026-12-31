#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::ui::sheets {

/// The drawing of a file, ready to be shown.
struct ReadDrawing {
    drawing::Drawing drawing;
    std::shared_ptr<const drawing::Model> model; // Of all files that the drawing shows
    drawing::DocumentInfo info;
    std::vector<std::string> problems; // Why files that it shows cannot be used

    /// Works out one sheet with all its views. Takes long for large models.
    [[nodiscard]] drawing::SheetGraphics Compose(std::size_t sheet) const { return drawing::Compose(drawing, sheet, *model, info); }
};

/// Whether a sheet has anything that the user put on it.
[[nodiscard]] bool HasContent(const drawing::Sheet& sheet);

/// Whether a file of this kind holds nothing but a drawing.
[[nodiscard]] bool IsDrawingFile(const std::filesystem::path& file);
/// Whether the properties of a document hold a drawing with something on it.
[[nodiscard]] bool HasDrawing(const std::map<std::string, std::string>& properties);

/// Reads a drawing in a file of its own, or the one inside a document or a presentation. Also reads the
/// models that it shows, and works as if they had just been opened. One that cannot be read leaves its
/// views empty. Takes long for large models, and can run on any thread.
/// With `released`, the folder of the files of a release, models and their parts come only from there, and one that does not
/// work with them counts as one that cannot be read. With `keepsFaults` it shows what works.
[[nodiscard]] kernel::Result<ReadDrawing> LoadDrawing(const std::filesystem::path& file, const std::filesystem::path& released = {},
                                                       bool keepsFaults = false);

} // namespace spark3d::ui::sheets
