#pragma once

#include "spark3d/document/document_types.hpp"

#include <initializer_list>

namespace spark3d::ui::desktop {

/// Leaves out inputs that the panel does not show, so that they have no hidden effect.
inline void Drop(document::FeatureNode& f, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        f.parameters.erase(name);
        f.formulas.erase(name);
    }
}

} // namespace spark3d::ui::desktop
