#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/configuration_table.hpp"

#include <array>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::document {

struct ComponentPart;

/// The record of a session that holds what a document says about itself.
inline constexpr std::string_view kProjectRecord = "project";

/// A property that the user named.
struct OwnProperty {
    std::string name;
    std::string value;

    bool operator==(const OwnProperty&) const = default;
};

/// What the user typed. A text that starts with "=" is put together from others, see Resolved.
struct ProjectProperties {
    std::string partNumber{}; // Empty: the name of the file
    std::string revision{};
    std::string title{};
    std::string description{};
    std::string comments{};
    std::string stockNumber{};
    std::string vendor{};
    std::string cost{};
    std::string designer{};
    std::string engineer{};
    std::string checkedBy{};
    std::string approvedBy{};
    std::string status{};
    std::string project{};
    std::string company{};
    std::string keywords{};
    std::string created{}; // Any date that the user typed
    std::string link{};    // A page about the part
    std::vector<OwnProperty> own{};

    bool operator==(const ProjectProperties&) const = default;
};

/// A property of every document. Lists, title blocks and formulas name it by `name`.
struct PropertyField {
    const char* name;
    std::string ProjectProperties::*text;
};

inline constexpr std::array<PropertyField, 18> kPropertyFields{{
    {"Part Number", &ProjectProperties::partNumber},
    {"Revision", &ProjectProperties::revision},
    {"Title", &ProjectProperties::title},
    {"Description", &ProjectProperties::description},
    {"Comments", &ProjectProperties::comments},
    {"Stock Number", &ProjectProperties::stockNumber},
    {"Vendor", &ProjectProperties::vendor},
    {"Cost", &ProjectProperties::cost},
    {"Designer", &ProjectProperties::designer},
    {"Engineer", &ProjectProperties::engineer},
    {"Checked By", &ProjectProperties::checkedBy},
    {"Approved By", &ProjectProperties::approvedBy},
    {"Status", &ProjectProperties::status},
    {"Project", &ProjectProperties::project},
    {"Company", &ProjectProperties::company},
    {"Keywords", &ProjectProperties::keywords},
    {"Created", &ProjectProperties::created},
    {"Link", &ProjectProperties::link},
}};

/// From the text of the record. An unreadable one counts as empty.
[[nodiscard]] ProjectProperties ParseProjectProperties(std::string_view text);
[[nodiscard]] std::string ProjectPropertiesText(const ProjectProperties& properties);
/// One step for Undo.
CommandResult StoreProjectProperties(ICommandSession& session, const ProjectProperties& properties);

/// Why these properties cannot be stored, or empty. Two of them must not have the same name.
[[nodiscard]] std::string CheckProperties(const ProjectProperties& properties);

/// The properties as the shown version of the document has them, when its table of sizes has columns for some.
[[nodiscard]] ProjectProperties OfVersion(ProjectProperties properties, const ConfigurationTable& table);

/// Texts by the name of the property.
using PropertyTexts = std::vector<std::pair<std::string, std::string>>;

/// Every property that says something, with its text as others see it. "=Plate <Width> x <Vendor>" becomes
/// "Plate 40 x Acme": a name in angle brackets stands for a parameter or another property, in upper or lower
/// case. A name that means nothing stays as it is. `exported` are parameters that are properties as well.
/// `inInches` are lengths that are written as "1 in" instead of "25.4", except in front of "mm".
[[nodiscard]] PropertyTexts Resolved(const ProjectProperties& properties, const std::map<std::string, double>& parameters,
                                     const std::vector<std::string>& exported = {}, const std::set<std::string>& inInches = {});
[[nodiscard]] PropertyTexts PropertiesOf(const ICommandSession& session);
[[nodiscard]] PropertyTexts PropertiesOf(const ComponentPart& part);

/// Finds a text by its name, in upper or lower case. Empty when there is none.
[[nodiscard]] std::string TextOf(const PropertyTexts& properties, std::string_view name);

} // namespace spark3d::document
