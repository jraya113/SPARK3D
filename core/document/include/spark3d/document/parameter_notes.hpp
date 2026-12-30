#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What the Parameters window knows beyond names and formulas, and the sizes of the features and sketches
// as a list. Zero Qt dependencies.
namespace spark3d::document {

inline constexpr std::string_view kParameterNotesRecord = "parameterNotes";

struct ParameterNote {
    std::string comment{};
    bool isKey = false;                 // One of those that matter, for the filter
    bool isExported = false;            // Also a property of the document
    std::vector<std::string> choices{}; // Formulas to choose from. Empty: any
    std::optional<ValueKind> kind{};    // What the user says it is. Nothing: see KindsOfParameters

    bool operator==(const ParameterNote&) const = default;
};

/// By the name of the parameter.
using ParameterNotes = std::map<std::string, ParameterNote>;

/// An unreadable text counts as empty.
[[nodiscard]] ParameterNotes ParseParameterNotes(std::string_view text);
/// Without the notes that say nothing.
[[nodiscard]] std::string ParameterNotesText(const ParameterNotes& notes);
/// Without what is about parameters that are gone.
[[nodiscard]] ParameterNotes ReadParameterNotes(const ICommandSession& session);
/// One step for Undo.
CommandResult StoreParameterNotes(ICommandSession& session, const ParameterNotes& notes);
/// The names of the parameters that are properties as well.
[[nodiscard]] std::vector<std::string> ExportedNames(const ParameterNotes& notes);

/// A size of a feature or a dimension of a sketch.
struct ModelValue {
    std::string featureId;
    std::string featureName;
    std::string parameter; // As in FormulaLink
    std::string label;     // English, such as "Distance"
    ValueKind kind = ValueKind::Length;
    double value = 0.0;
    std::string formula{}; // Empty for a plain number
};

/// In the order of the history. Leaves out what is no size, such as switches, and dimensions that only show one.
[[nodiscard]] std::vector<ModelValue> ModelValues(const ICommandSession& session);

/// Gives a size of the model a name: makes a parameter with its value or formula, and lets the size follow it.
CommandResult NameModelValue(ICommandSession& session, const ModelValue& value, const std::string& name);

/// Where the parameter is used, such as "Extrude1: Distance" or another parameter.
[[nodiscard]] std::vector<std::string> UsesOf(const ICommandSession& session, std::string_view parameter);

/// Whether each parameter is a length, an angle or a plain number: as its note says, or else as the sizes that
/// follow it. One that nothing tells about counts as a length.
[[nodiscard]] std::map<std::string, ValueKind> KindsOfParameters(const ICommandSession& session);

} // namespace spark3d::document
