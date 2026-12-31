#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/welds.hpp"

#include <QString>
#include <QStringList>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The kinds of welds in the order of document::WeldKind.
[[nodiscard]] QStringList WeldKindNames();
/// The length and volume of a weld, and what to look at, in lines.
[[nodiscard]] QString WeldText(const document::WeldFacts& facts, document::LengthUnit unit);

/// The commands for many welds at once.
class WeldCommands {
public:
    explicit WeldCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}
    /// Finds the places where parts meet and welds the ones that the user keeps.
    void WeldAll();

private:
    [[nodiscard]] QString LineOf(const document::FeatureNode& weld) const;
    void Add(const std::vector<document::FeatureNode>& welds);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
