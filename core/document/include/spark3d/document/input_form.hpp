#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/project_properties.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Forms that the user makes: a window with the values of a document that matter to whoever uses it.
// Zero Qt dependencies.
namespace spark3d::document {

inline constexpr std::string_view kFormsRecord = "forms";

struct FormItem {
    /// Saved by name.
    enum class Kind {
        Text,     // Only says something
        Value,    // A field for a parameter, or a list when it has choices
        Slider,   // A parameter between `low` and `high`
        Switch,   // A parameter that is 0 or 1
        Property, // A property of the document
        Button,   // Sets several parameters at once, see `set`
        Include,  // Switches a feature on and off
    };
    Kind kind = Kind::Text;
    std::string target{}; // The parameter, the property, or the ID of the feature
    std::string label{};  // Empty: the name of the target
    double low = 0.0;
    double high = 100.0;
    double step = 1.0;
    std::vector<ParameterInput> set{};

    bool operator==(const FormItem&) const = default;
};

struct InputForm {
    std::string name;
    std::vector<FormItem> items;
    bool opensWithDocument = false;

    bool operator==(const InputForm&) const = default;
};

/// An unreadable text counts as empty.
[[nodiscard]] std::vector<InputForm> ParseForms(std::string_view text);
[[nodiscard]] std::string FormsText(const std::vector<InputForm>& forms);
[[nodiscard]] std::vector<InputForm> ReadForms(const ICommandSession& session);
/// One step for Undo. Fails when two forms have the same name.
CommandResult StoreForms(ICommandSession& session, const std::vector<InputForm>& forms);

/// Reads "width = 40; height = width / 2" for a button. Nothing when it is not like that.
[[nodiscard]] std::optional<std::vector<ParameterInput>> ParseSettings(std::string_view text);
[[nodiscard]] std::string SettingsText(const std::vector<ParameterInput>& settings);

} // namespace spark3d::document
