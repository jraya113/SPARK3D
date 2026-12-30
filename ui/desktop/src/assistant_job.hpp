#pragma once

#include "spark3d/document/command_session.hpp"

#include <cstdint>
#include <string>

namespace spark3d::ui::desktop {

/// Joins the changes that an assistant makes for one task into one step for undo. While the job goes on, each
/// change is a step of its own and shows at once. Changes of the person in between keep all steps apart.
/// To be used in the thread of the document.
class AssistantJob {
public:
    explicit AssistantJob(document::ICommandSession& session) : session_(session) {}

    enum class Outcome {
        NoJob,
        Unchanged,
        Joined,
        KeptApart, // Someone else changed the document, or there were more steps than undo keeps.
    };

    void Begin(std::string name);
    /// Before a change of the assistant: notices what others did since its last one.
    void NoteOthers();
    /// After a change of the assistant.
    void NoteChange();
    /// Joins the steps. When that is not possible, they stay as they are.
    Outcome End();
    /// Ends the job and leaves its steps as they are.
    void Forget() { isOpen_ = false; }
    [[nodiscard]] bool IsOpen() const { return isOpen_; }

private:
    /// Repeats the steps that End() has taken back.
    void Restore(int steps);

    document::ICommandSession& session_;
    std::string name_;
    std::uint64_t start_ = 0; // Contents of the document
    std::uint64_t last_ = 0;
    bool isOpen_ = false;
    bool isShared_ = false;
};

} // namespace spark3d::ui::desktop
