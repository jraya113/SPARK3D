#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace spark3d::drawing {

/// The drawing of a document, with undo and redo.
class DrawingEditor {
public:
    DrawingEditor();

    [[nodiscard]] const Drawing& Get() const { return drawing_; }
    /// Starts over with this drawing and forgets all steps.
    void Reset(Drawing drawing);

    /// Runs `change` as one step. A step that changes nothing is not kept.
    void Change(const std::string& name, const std::function<void(Drawing&)>& change);

    [[nodiscard]] bool CanUndo() const { return !undo_.empty(); }
    [[nodiscard]] bool CanRedo() const { return !redo_.empty(); }
    [[nodiscard]] std::string UndoName() const { return CanUndo() ? undo_.back().name : std::string(); }
    [[nodiscard]] std::string RedoName() const { return CanRedo() ? redo_.back().name : std::string(); }
    bool Undo();
    bool Redo();

    /// Changes with the drawing, and comes back with it on undo.
    [[nodiscard]] std::uint64_t ContentId() const { return contentId_; }

private:
    struct Step {
        std::string name;
        Drawing drawing; // On the other side of the step
        std::uint64_t contentId;
    };
    bool Move(std::vector<Step>& from, std::vector<Step>& to);

    Drawing drawing_;
    std::uint64_t contentId_ = 1;
    std::uint64_t lastId_ = 1;
    std::vector<Step> undo_;
    std::vector<Step> redo_;
};

} // namespace spark3d::drawing
