#pragma once

#include "spark3d/document/document_types.hpp"

#include <QString>

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// "Extrude" becomes "Extrude1", or the next free number.
inline std::string NumberedName(const std::string& name, const std::vector<document::FeatureNode>& features) {
    if (name.empty()) {
        return name;
    }
    int highest = 0;
    for (const auto& f : features) {
        if (f.name.starts_with(name)) {
            highest = std::max(highest, QString::fromStdString(f.name.substr(name.size())).toInt());
        }
    }
    return name + std::to_string(highest + 1);
}

} // namespace spark3d::ui::desktop
