#pragma once

#include "spark3d/document/command_session.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

/// Collects what an add-on changes on a copy of the document, so that it becomes one undo step, or nothing at all.
class AddonEdit {
public:
    explicit AddonEdit(document::ICommandSession& session) : session_(session) {}

    [[nodiscard]] bool IsOpen() const { return copy_ != nullptr; }
    void Begin(std::string title);
    /// Forgets the changes.
    void Cancel() { copy_.reset(); }
    /// Takes the changes over into the document. Fails when the person has changed it since Begin.
    [[nodiscard]] document::CommandResult End();
    /// Whether the copy differs from the document as it was at Begin
    [[nodiscard]] bool HasChanges() const { return copy_ && copy_->ContentId() != start_; }

    /// What the add-on sees: the copy while there is one, otherwise the document.
    [[nodiscard]] document::ICommandSession& Document() { return copy_ ? *copy_ : session_; }

private:
    document::ICommandSession& session_;
    std::unique_ptr<document::ICommandSession> copy_;
    std::uint64_t start_ = 0; // The content at Begin
    std::string title_;
};

} // namespace spark3d::ui::desktop
