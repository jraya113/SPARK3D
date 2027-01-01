#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/part_parameter.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Parameters across an assembly: every parameter of every placed part has a name in the assembly, such as Box_width.
// The assembly can let one follow a formula. It keeps the formula, and the part only gets the number, so that the part
// still opens on its own.
namespace spark3d::document {

inline constexpr std::string_view kPartParametersRecord = "partParameters";

/// A parameter of a part that follows a formula of the assembly.
struct PartDriver {
    std::string componentId; // One of the places of the part
    std::string featureId;   // As in PartParameter
    std::string parameter;
    std::string formula;     // With the names of the assembly

    bool operator==(const PartDriver&) const = default;
};

/// A parameter of a placed part in the assembly.
struct PlacedParameter {
    std::string name; // "Box_width"
    std::string partName;
    std::string file; // As in FeatureNode::componentFile
    std::string componentId;
    PartParameter own;
    std::string driver{};    // The formula of the assembly, or empty
    double value = 0.0;      // What the assembly wants it to be
    std::string whyFixed{};  // Why it cannot change here, or empty
};

/// New formulas for the parameters of one part file.
struct PartChange {
    std::string file;
    std::vector<ParameterInput> parameters{};
    std::vector<FormulaLink> links{};
};

/// What typing a formula for a parameter means.
struct PartEdit {
    std::vector<PartDriver> drivers; // All that the assembly has from then on
    std::optional<PartChange> change; // What goes straight into the part
    std::string file{};               // Of the part
};

[[nodiscard]] std::vector<PartDriver> ReadPartDrivers(const ICommandSession& session);
/// One step for Undo. Refuses circles, with their names.
CommandResult WritePartDrivers(ICommandSession& session, ComponentLibrary& library, const std::vector<PartDriver>& drivers);

/// Each part file once, in the order of the assembly. Fails when the formulas have no result.
[[nodiscard]] kernel::Result<std::vector<PlacedParameter>> PlacedParameters(const ICommandSession& session, ComponentLibrary& library);

/// A number or a formula with names of the same part goes into the part. Any other formula stays in the assembly.
[[nodiscard]] kernel::Result<PartEdit> PlanPartEdit(const ICommandSession& session, ComponentLibrary& library, std::string_view name, std::string_view formula);

/// The parts whose numbers differ from what the assembly wants
[[nodiscard]] kernel::Result<std::vector<PartChange>> ChangesFromDrivers(const ICommandSession& session, ComponentLibrary& library);

/// In the open document of the part, as one step for Undo
CommandResult ChangePart(ICommandSession& part, const PartChange& change);
/// Why the part cannot have these sizes, or nothing. Changes nothing.
[[nodiscard]] std::optional<std::string> WhyRefused(const PartChange& change, ComponentLibrary& library);
/// The sizes that the assembly wants and a part does not have, with their names in the assembly. Commas between them.
[[nodiscard]] std::string SizesNotReached(const std::vector<PlacedParameter>& all);
[[nodiscard]] bool IsReached(const PlacedParameter& size);
/// In memory only, see PartDrafts. The file stays as it is.
[[nodiscard]] kernel::Result<bool> ChangeDraft(const PartChange& change, ComponentLibrary& library);

/// The files with a draft that the document uses, also inside of its parts. A part comes before those that use it.
[[nodiscard]] std::vector<std::string> DraftsUsedBy(const ICommandSession& session, const ComponentLibrary& library);

} // namespace spark3d::document
