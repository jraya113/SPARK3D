#include "addon_edit.hpp"

#include <utility>

namespace spark3d::ui::desktop {

void AddonEdit::Begin(std::string title) {
    copy_ = session_.Copy();
    start_ = session_.ContentId();
    title_ = std::move(title);
}

document::CommandResult AddonEdit::End() {
    const auto changed = std::exchange(copy_, nullptr);
    if (!changed || changed->ContentId() == start_) {
        document::CommandResult nothing;
        nothing.ok = true;
        return nothing;
    }
    if (session_.ContentId() != start_) {
        return document::CommandResult::Failure(title_, "The document was changed in the meantime, so the changes of the add-on were left out");
    }
    return session_.Adopt(title_, *changed);
}

} // namespace spark3d::ui::desktop
