#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

enum class DiffKind {
    Added,
    Removed,
    Modified,
};

struct ElementDiffEntry {
    DiffKind kind = DiffKind::Modified;
    std::string globalId;
    std::string name;
    std::string summary;
    double deltaVolumeM3 = 0.0;
    /// What is different in a modified part: place, shape, material, phase, type, name or level
    std::vector<std::string> changes{};
};

struct ModelDiffReport {
    std::size_t addedCount = 0;
    std::size_t removedCount = 0;
    std::size_t modifiedCount = 0;
    double deltaTotalVolumeM3 = 0.0;
    double deltaEstimatedCost = 0.0;
    std::vector<ElementDiffEntry> entries;

    [[nodiscard]] bool HasChanges() const noexcept { return !entries.empty(); }
};

/// Pure headless C++20 BIM Revision Comparison tool (zero Qt).
/// Compares two `IfcDocument` revisions and reports added, removed, moved/resized,
/// material-changed, and phase-changed elements with volume/cost deltas.
class BimModelDiff {
public:
    [[nodiscard]] static ModelDiffReport Compare(
        const IfcDocument& baseline,
        const IfcDocument& revised,
        double geometryToleranceM = 1e-3);

    [[nodiscard]] static std::string FormatReportText(const ModelDiffReport& report);
};

} // namespace spark3d::bim
