#pragma once

// How the tablet calls the steps of a part and their settings, and the icons of the steps.

#include "spark3d/document/document_types.hpp"

#include <QString>

#include <map>
#include <string>

namespace spark3d::ui::tablet {

/// Parameters that pick one of several variants, so a bare number means nothing to the person.
[[nodiscard]] bool IsChoice(const std::string& parameter);

/// Settings that are on or off, in words that say what "on" does.
[[nodiscard]] const std::map<std::string, const char*>& Switches();

/// How a setting is called.
[[nodiscard]] QString LabelOf(const std::string& parameter);

/// The name of an icon in the library of icons.
[[nodiscard]] const char* IconOf(const document::FeatureNode& feature);

/// What a step without a name of its own is called.
[[nodiscard]] QString NameOf(document::FeatureType type);

} // namespace spark3d::ui::tablet
