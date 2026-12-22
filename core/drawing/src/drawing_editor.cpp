#include "spark3d/drawing/drawing_editor.hpp"

#include "spark3d/drawing/drawing_file.hpp"

#include <utility>

namespace spark3d::drawing {

DrawingEditor::DrawingEditor()
    : drawing_(NewDrawing()) {}

void DrawingEditor::Reset(Drawing drawing) {
    drawing_ = std::move(drawing);
    contentId_ = ++lastId_;
    undo_.clear();
    redo_.clear();
}

void DrawingEditor::Change(const std::string& name, const std::function<void(Drawing&)>& change) {
    constexpr std::size_t kMostSteps = 200;
    Drawing changed = drawing_;
    change(changed);
    if (Serialize(changed) == Serialize(drawing_)) {
        return;
    }
    undo_.push_back({name, std::exchange(drawing_, std::move(changed)), contentId_});
    if (undo_.size() > kMostSteps) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
    contentId_ = ++lastId_;
}

bool DrawingEditor::Move(std::vector<Step>& from, std::vector<Step>& to) {
    if (from.empty()) {
        return false;
    }
    Step step = std::move(from.back());
    from.pop_back();
    to.push_back({step.name, std::exchange(drawing_, std::move(step.drawing)), std::exchange(contentId_, step.contentId)});
    return true;
}

bool DrawingEditor::Undo() {
    return Move(undo_, redo_);
}

bool DrawingEditor::Redo() {
    return Move(redo_, undo_);
}

} // namespace spark3d::drawing
