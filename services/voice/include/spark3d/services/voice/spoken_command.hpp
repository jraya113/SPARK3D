#pragma once

#include <string>
#include <vector>

namespace spark3d::services::voice {

/// One thing that a person asked for in words.
struct SpokenCommand {
    enum class Action {
        Unknown,       // `name` holds the words without filler, so that a button of this name can be found
        StartSketch,   // On `name`: XY, XZ, YZ, a side such as "top", or empty for the selected face
        FinishSketch,
        CancelSketch,
        Draw,          // `arguments` is a shape as ModelApi takes it. A line may have a length and a direction instead of ends
        CloseShape,    // Draws a line back to where the lines began
        AddFeature,    // `arguments` is a feature as ModelApi takes it, without what the open document decides
        ChangeValue,   // `name` is what to change, `value` the new value
        DeleteLast,
        Delete,        // The feature called `name`
        Select,        // `name` is a side such as "top", or empty to select nothing
        View,          // `name` is front, back, left, right, top, bottom, home, fit, previous or face
        Undo,
        Redo,
        NewPart,
        Save,
        Accept,        // The open panel
        Cancel,
        Help,
        StopListening,
    };
    Action action = Action::Unknown;
    std::string name;
    std::string arguments; // JSON
    double value = 0.0;
    std::string heard;   // The words that this command came from
    std::string problem; // What is missing, in plain words. The command cannot be carried out then

    friend bool operator==(const SpokenCommand&, const SpokenCommand&) = default;
};

/// Turns speech into commands. Works by fixed rules, without a language model, so the same words
/// always do the same. Lengths come out in millimeters and angles in degrees. "Extrude ten
/// millimeters, then fillet all edges two millimeters" gives two commands.
///
/// Features carry these extra fields for the program to resolve: "edges" may be "all", "top",
/// "bottom", "vertical" or "selected", "face" and "faces" may be "selected", and "repeat" is "last".
[[nodiscard]] std::vector<SpokenCommand> ParseSpeech(const std::string& text);

/// Examples of what can be said, grouped for a list of help.
struct SpokenExamples {
    const char* topic;
    std::vector<const char*> examples;
};
[[nodiscard]] const std::vector<SpokenExamples>& ExamplesOfSpeech();

/// Text that prepares a speech recognizer for the words of this program.
[[nodiscard]] const char* SpeechHint();

} // namespace spark3d::services::voice
