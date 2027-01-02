#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/mbd/annotation_rules.hpp"

#include <QString>

#include <functional>
#include <string>
#include <vector>

// The rules of annotations that a company keeps in its vault.
namespace spark3d::ui::desktop {

class PdmPage;

/// What the window of the rules needs to share them.
struct RuleSharing {
    bool isAllowed = false; // The user is an administrator of the vault that is connected
    QString vault;          // Its name
    /// Puts `after` in place of `before`, which is in the order of the names, and waits. Returns the texts that the vault has then.
    std::function<kernel::Result<std::vector<std::string>>(const std::vector<mbd::RuleSet>& before, const std::vector<mbd::RuleSet>& after)> send;
};
/// `page` can be null when the vault was not opened yet.
[[nodiscard]] RuleSharing SharingWith(PdmPage* page);

/// Keeps the rules of the vault on this computer from now on, whenever the page has read the vault.
void FollowCompanyRules(PdmPage& page);

} // namespace spark3d::ui::desktop
