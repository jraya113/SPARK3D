#include "assistant_job.hpp"

#include <utility>

namespace spark3d::ui::desktop {

void AssistantJob::Begin(std::string name) {
    name_ = std::move(name);
    start_ = last_ = session_.ContentId();
    isOpen_ = true;
    isShared_ = false;
}

void AssistantJob::NoteOthers() {
    isShared_ = isShared_ || session_.ContentId() != last_;
}

void AssistantJob::NoteChange() {
    last_ = session_.ContentId();
}

AssistantJob::Outcome AssistantJob::End() {
    if (!std::exchange(isOpen_, false)) {
        return Outcome::NoJob;
    }
    NoteOthers();
    if (isShared_) {
        return Outcome::KeptApart;
    }
    if (last_ == start_) {
        return Outcome::Unchanged;
    }
    const auto finished = session_.Copy();
    int steps = 0;
    while (session_.ContentId() != start_ && session_.CanUndo() && session_.Undo().ok) {
        ++steps;
    }
    if (session_.ContentId() != start_ || !session_.Adopt(name_, *finished).ok) {
        Restore(steps);
        return Outcome::KeptApart;
    }
    return Outcome::Joined;
}

void AssistantJob::Restore(int steps) {
    while (steps > 0 && session_.Redo().ok) {
        --steps;
    }
}

} // namespace spark3d::ui::desktop
