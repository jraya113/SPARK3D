#include "spark3d/bim/auto_classifier.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace spark3d::bim {

namespace {

std::string Lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string NearestLevelId(const IfcElement& el, const std::vector<IfcLevel>& levels) {
    if (levels.empty()) return el.levelGlobalId;
    const double z = el.bounds.min.z;
    double bestDist = 1e9;
    std::string bestId = el.levelGlobalId;
    for (const auto& lvl : levels) {
        const double d = std::abs(z - lvl.elevationMeters);
        if (d < bestDist) {
            bestDist = d;
            bestId = lvl.globalId;
        }
    }
    return bestId;
}

} // namespace

ClassificationResult BimAutoClassifier::ClassifyElement(
    const IfcElement& el,
    const std::vector<IfcLevel>& levels) {
    ClassificationResult r;
    r.elementGlobalId = el.globalId;
    r.originalType = el.type;
    r.classifiedType = el.type;
    r.classifiedDiscipline = el.discipline;
    r.assignedLevelId = NearestLevelId(el, levels);

    const double sx = std::max(1e-4, el.bounds.SizeX());
    const double sy = std::max(1e-4, el.bounds.SizeY());
    const double sz = std::max(1e-4, el.bounds.SizeZ());
    const double planMax = std::max(sx, sy);
    const double planMin = std::min(sx, sy);
    const double footprint = sx * sy;
    const std::string hint = Lower(el.name + " " + el.materialName);

    // 1. Name / material keyword hints (high confidence)
    if (hint.find("duct") != std::string::npos || hint.find("hvac") != std::string::npos ||
        hint.find("ahu") != std::string::npos || hint.find("vav") != std::string::npos) {
        r.classifiedType = IfcElementType::Duct;
        r.classifiedDiscipline = IfcDiscipline::MEP;
        r.confidence = 0.95;
        r.rationale = "Matched HVAC/duct keyword hint";
    } else if (hint.find("pipe") != std::string::npos || hint.find("plumb") != std::string::npos ||
               hint.find("copper") != std::string::npos) {
        r.classifiedType = IfcElementType::Pipe;
        r.classifiedDiscipline = IfcDiscipline::MEP;
        r.confidence = 0.95;
        r.rationale = "Matched plumbing/pipe keyword hint";
    } else if (hint.find("door") != std::string::npos) {
        r.classifiedType = IfcElementType::Door;
        r.classifiedDiscipline = IfcDiscipline::Architecture;
        r.confidence = 0.94;
        r.rationale = "Matched door keyword hint";
    } else if (hint.find("window") != std::string::npos || hint.find("glass") != std::string::npos ||
               hint.find("glaz") != std::string::npos) {
        r.classifiedType = IfcElementType::Window;
        r.classifiedDiscipline = IfcDiscipline::Architecture;
        r.confidence = 0.92;
        r.rationale = "Matched glazing/window keyword hint";
    } else if (hint.find("foot") != std::string::npos) {
        r.classifiedType = IfcElementType::Footing;
        r.classifiedDiscipline = IfcDiscipline::Structure;
        r.confidence = 0.94;
        r.rationale = "Matched footing keyword hint";
    } else if (hint.find("roof") != std::string::npos) {
        r.classifiedType = IfcElementType::Roof;
        r.classifiedDiscipline = IfcDiscipline::Architecture;
        r.confidence = 0.93;
        r.rationale = "Matched roof keyword hint";
    }
    // 2. Pure geometric solid heuristics (BricsCAD BIMIFY style)
    else if (el.bounds.max.z <= 0.15 && sz <= 0.8 && footprint >= 0.4) {
        r.classifiedType = IfcElementType::Footing;
        r.classifiedDiscipline = IfcDiscipline::Structure;
        r.confidence = 0.82;
        r.rationale = "Low pad at/below grade -> Footing";
    } else if (sz <= 0.45 && footprint >= 4.0) {
        const bool isHigh = el.bounds.min.z >= 5.5;
        r.classifiedType = isHigh ? IfcElementType::Roof : IfcElementType::Slab;
        r.classifiedDiscipline = isHigh ? IfcDiscipline::Architecture : IfcDiscipline::Structure;
        r.confidence = 0.88;
        r.rationale = isHigh ? "Large thin horizontal plane at top elevation -> Roof"
                             : "Large thin horizontal plane -> Slab";
    } else if (sz >= 1.8 && planMax <= 0.85 && planMin <= 0.85) {
        r.classifiedType = IfcElementType::Column;
        r.classifiedDiscipline = IfcDiscipline::Structure;
        r.confidence = 0.86;
        r.rationale = "Tall slender vertical prism -> Column";
    } else if (sz >= 1.5 && planMin <= 0.60 && (planMax / planMin) >= 3.0) {
        r.classifiedType = IfcElementType::Wall;
        r.classifiedDiscipline = IfcDiscipline::Architecture;
        r.confidence = 0.90;
        r.rationale = "Tall thin planar prism (aspect >= 3:1) -> Wall";
    } else if (planMax >= 2.0 && planMin <= 0.65 && sz <= 0.90 && el.bounds.min.z >= 1.8) {
        r.classifiedType = IfcElementType::Beam;
        r.classifiedDiscipline = IfcDiscipline::Structure;
        r.confidence = 0.84;
        r.rationale = "Elevated slender horizontal member -> Beam";
    } else if (planMax >= 1.5 && planMin <= 0.40 && sz <= 0.40 && el.bounds.min.z >= 1.5) {
        r.classifiedType = IfcElementType::Duct;
        r.classifiedDiscipline = IfcDiscipline::MEP;
        r.confidence = 0.72;
        r.rationale = "Elevated thin linear run -> Duct";
    } else {
        r.confidence = 0.35;
        r.rationale = "Ambiguous geometry; kept existing classification";
    }

    r.changed = (r.classifiedType != r.originalType) || (r.classifiedDiscipline != el.discipline);
    return r;
}

BimifyReport BimAutoClassifier::ClassifyDocument(IfcDocument& doc, bool onlyGeneric) {
    BimifyReport report;
    const auto levels = doc.Levels();
    double confSum = 0.0;

    // Copy IDs first so we can safely update elements in place
    std::vector<std::string> ids;
    ids.reserve(doc.Elements().size());
    for (const auto& el : doc.Elements()) {
        if (onlyGeneric && el.type != IfcElementType::Generic) continue;
        ids.push_back(el.globalId);
    }

    for (const auto& id : ids) {
        auto el = doc.FindElement(id);
        if (!el) continue;
        ++report.scannedCount;
        auto res = ClassifyElement(*el, levels);
        confSum += res.confidence;
        if (res.changed) {
            el->type = res.classifiedType;
            el->discipline = res.classifiedDiscipline;
            if (!res.assignedLevelId.empty()) {
                el->levelGlobalId = res.assignedLevelId;
            }
            el->properties["BimifyConfidence"] = NumberText(res.confidence);
            el->properties["BimifyRationale"] = res.rationale;
            (void)doc.UpdateElement(*el);
            ++report.classifiedCount;
        }
        report.results.push_back(std::move(res));
    }

    if (report.scannedCount > 0) {
        report.averageConfidence = confSum / static_cast<double>(report.scannedCount);
    }
    return report;
}

} // namespace spark3d::bim
