#pragma once

#include "pdm_page.hpp"
#include "ribbon_builder.hpp"

#include <functional>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// The buttons for the commands of Spark Vault.
struct PdmRibbon {
    std::vector<RibbonGroup> groups;
    std::vector<std::pair<QToolButton*, PdmCommand>> buttons; // To enable them as PdmPage::Can says
};

/// Without a document of its own, a program has no use for the commands about the open one. `openWith` are more ways to
/// open a file, beside Open.
[[nodiscard]] PdmRibbon MakePdmRibbon(QWidget* parent, const std::function<void(PdmCommand)>& run, bool hasDocument = true,
                                      const std::vector<RibbonItem>& openWith = {});

} // namespace spark3d::ui::desktop
