#pragma once

#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <deque>
#include <optional>
#include <string>

namespace spark3d::ui::desktop {

/// The building as the document keeps it: a text. Reading a large one takes a second, so the last few buildings stay
/// here with their texts, for the next change and for Undo and Redo.
class BuildingRecord {
public:
    /// Reads `text` when it is not the current one. True when the building changed.
    bool Read(std::string text);
    /// The text for the document. Reading it again takes no time.
    [[nodiscard]] std::string Write(bim::IfcDocument building);

    /// Nothing when the document has none, or when it could not be read.
    [[nodiscard]] const std::optional<bim::IfcDocument>& Building() const { return building_; }
    [[nodiscard]] const std::string& Error() const { return error_; }
    [[nodiscard]] bool HasText() const { return !text_.empty(); }

private:
    struct Entry {
        std::string text;
        bim::IfcDocument building;
    };
    void Remember(std::string text, bim::IfcDocument building);

    bim::BuildingText writer_;
    std::string text_;
    std::string error_;
    std::optional<bim::IfcDocument> building_;
    std::deque<Entry> recent_; // The newest one first
};

} // namespace spark3d::ui::desktop
