#pragma once

#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

/// Values by name that a file has and this program does not know, each as JSON text. They are written back as they were.
using OtherValues = std::map<std::string, std::string>;

/// Screws, nuts and the like that are put in
struct StepFastener {
    std::string name;
    std::string size;   // "M6 x 45"
    std::string torque; // With its unit
    int count = 1;
    OtherValues others{};

    friend bool operator==(const StepFastener&, const StepFastener&) = default;
};

struct StepTool {
    std::string name;
    std::string setting; // With its unit, such as a torque or a width
    int count = 1;
    std::string picture{}; // A file in the folder of the media. Can be empty
    OtherValues others{};

    friend bool operator==(const StepTool&, const StepTool&) = default;
};

struct StepNote {
    std::string kind; // "info", "caution", "warning" or "check". Shown like "info" when it is another one
    std::string text;
    OtherValues others{};

    friend bool operator==(const StepNote&, const StepNote&) = default;
};

struct StepAttachment {
    std::string kind;  // "picture", "video", "audio" or "drawing". Not shown when it is another one
    std::string media; // A file in the folder of the media, which can be missing
    std::string caption;
    int page = 0; // The one that a drawing begins with, from 1. 0 without one
    OtherValues others{};

    friend bool operator==(const StepAttachment&, const StepAttachment&) = default;
};

/// One step of the assembly manual: what goes on, and the instructions for it, which other programs write.
struct PresentationStep {
    std::string title; // Can be empty
    std::vector<std::string> bodies;
    std::string id{};   // No other step of the view has it. Can be empty
    std::string text{}; // What to do
    std::vector<StepFastener> fasteners{};
    std::vector<StepTool> tools{};
    std::vector<StepNote> notes{};
    std::vector<StepAttachment> attachments{};
    OtherValues others{};

    /// Has more than a title and bodies
    [[nodiscard]] bool HasInstructions() const;

    friend bool operator==(const PresentationStep&, const PresentationStep&) = default;
};

/// `changed` with the instructions of the steps `before`, for a program that puts only titles and bodies in another order.
/// Instructions go to the step that now has the first body of their old one. A step whose bodies came in an earlier one, or
/// are gone, stays behind that and behind the one that it followed. Steps that were joined have the instructions of both.
[[nodiscard]] std::vector<PresentationStep> WithInstructions(const std::vector<PresentationStep>& before, std::vector<PresentationStep> changed);

} // namespace spark3d::document
