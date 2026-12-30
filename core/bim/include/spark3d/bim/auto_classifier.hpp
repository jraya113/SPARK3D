#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <vector>

namespace spark3d::bim {

struct ClassificationResult {
    std::string elementGlobalId;
    IfcElementType originalType = IfcElementType::Generic;
    IfcElementType classifiedType = IfcElementType::Generic;
    IfcDiscipline classifiedDiscipline = IfcDiscipline::Architecture;
    std::string assignedLevelId;
    double confidence = 0.0; // 0..1
    std::string rationale;
    bool changed = false;
};

struct BimifyReport {
    std::size_t scannedCount = 0;
    std::size_t classifiedCount = 0;
    double averageConfidence = 0.0;
    std::vector<ClassificationResult> results;
};

/// Pure C++20 BricsCAD-style `BIMIFY` auto-classifier (zero Qt).
/// Infers IFC element types, disciplines, and nearest levels from raw 3D bounding-box
/// geometry, aspect ratios, elevation bands, and optional name/material hints.
class BimAutoClassifier {
public:
    /// Classifies a single element without mutating `doc`.
    [[nodiscard]] static ClassificationResult ClassifyElement(
        const IfcElement& el,
        const std::vector<IfcLevel>& levels = {});

    /// Classifies all `Generic` (or all, if `onlyGeneric == false`) elements in `doc`,
    /// mutates them in place, and returns a full confidence report.
    [[nodiscard]] static BimifyReport ClassifyDocument(
        IfcDocument& doc,
        bool onlyGeneric = true);
};

} // namespace spark3d::bim
