#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/mbd/weld_symbols.hpp"

#include <QString>
#include <QStringList>

#include <optional>
#include <set>
#include <string>
#include <vector>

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
    /// Asks whether the welds go into a file with the whole model, when there are any. An empty list is everything, and
    /// nothing means that the user wants no file.
    [[nodiscard]] std::optional<std::vector<std::string>> BodiesToExport();

private:
    [[nodiscard]] QString LineOf(const document::FeatureNode& weld) const;
    void Add(const std::vector<mbd::ProposedWeld>& welds, std::set<int> keptSymbols);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
