#include "spark3d/presentation/presentation_engine.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spark3d::presentation {

void PresentationEngine::AddOrUpdateStep(PresentationDocument& doc, const BuildStep& step) {
    for (auto& existing : doc.steps) {
        if (existing.id == step.id && !step.id.empty()) {
            existing = step;
            SortSteps(doc);
            return;
        }
    }
    doc.steps.push_back(step);
    SortSteps(doc);
}

void PresentationEngine::SortSteps(PresentationDocument& doc) {
    std::stable_sort(doc.steps.begin(), doc.steps.end(),
                     [](const BuildStep& a, const BuildStep& b) {
                         return a.orderIndex < b.orderIndex;
                     });
}

std::vector<std::string> PresentationEngine::SyncWithLivingModel(
    PresentationDocument& doc,
    const std::vector<std::string>& activeBodyIds) {
    const std::unordered_set<std::string> liveSet(activeBodyIds.begin(), activeBodyIds.end());
    std::vector<std::string> staleStepIds;

    for (const auto& step : doc.steps) {
        bool stale = false;
        for (const auto& ps : step.partStates) {
            if (liveSet.find(ps.partId) == liveSet.end()) {
                stale = true;
                break;
            }
        }
        if (!stale) {
            for (const auto& c : step.callouts) {
                if (!c.partId.empty() && liveSet.find(c.partId) == liveSet.end()) {
                    stale = true;
                    break;
                }
            }
        }
        if (stale) {
            staleStepIds.push_back(step.id);
        }
    }
    return staleStepIds;
}

std::vector<std::string> PresentationEngine::SyncFromAssemblyInstances(
    PresentationDocument& doc,
    const std::vector<assembly::ComponentInstance>& instances,
    const std::vector<assembly::BomRow>& bom) {
    doc.partCatalog.clear();
    doc.partCatalog.reserve(bom.size());
    for (const auto& row : bom) {
        PresentationPartInfo info;
        info.partId = row.partNumber;
        info.partNumber = row.partNumber;
        info.partName = row.name.empty() ? row.partNumber : row.name;
        info.material = row.material;
        info.quantity = row.quantity;
        doc.partCatalog.push_back(std::move(info));
    }

    std::unordered_map<std::string, const assembly::ComponentInstance*> instById;
    std::unordered_set<std::string> liveIds;
    instById.reserve(instances.size());
    liveIds.reserve(instances.size() + bom.size());

    for (const auto& row : bom) {
        liveIds.insert(row.partNumber);
    }
    for (const auto& inst : instances) {
        instById[inst.instanceId] = &inst;
        liveIds.insert(inst.instanceId);
        liveIds.insert(inst.partNumber);
    }

    std::vector<std::string> staleStepIds;
    for (auto& step : doc.steps) {
        bool stale = false;
        for (auto& ps : step.partStates) {
            const auto it = instById.find(ps.partId);
            if (it != instById.end()) {
                if (ps.transformPath.empty()) {
                    PartTransformKey baseKey;
                    baseKey.timeSec = 0.0;
                    baseKey.translation = it->second->transform.translation;
                    baseKey.rotationDeg = it->second->transform.rotationDeg;
                    ps.transformPath.push_back(baseKey);
                }
            } else if (liveIds.find(ps.partId) == liveIds.end()) {
                stale = true;
            }
        }
        if (!stale) {
            for (const auto& c : step.callouts) {
                if (!c.partId.empty() && liveIds.find(c.partId) == liveIds.end()) {
                    stale = true;
                    break;
                }
            }
        }
        if (stale) {
            staleStepIds.push_back(step.id);
        }
    }
    return staleStepIds;
}

std::vector<MbomRow> PresentationEngine::GenerateMbom(const PresentationDocument& doc) {
    std::vector<MbomRow> rows;
    std::unordered_map<std::string, std::size_t> partRow;

    for (const auto& p : doc.partCatalog) {
        MbomRow row;
        row.itemNo = static_cast<int>(rows.size() + 1);
        row.partId = p.partId;
        row.partNumber = p.partNumber;
        row.name = p.partName.empty() ? p.partId : p.partName;
        row.material = p.material;
        row.quantity = p.quantity;
        partRow[p.partId] = rows.size();
        rows.push_back(std::move(row));
    }

    for (const auto& step : doc.steps) {
        for (const auto& ps : step.partStates) {
            auto it = partRow.find(ps.partId);
            if (it == partRow.end()) {
                MbomRow row;
                row.itemNo = static_cast<int>(rows.size() + 1);
                row.partId = ps.partId;
                row.name = ps.partId;
                row.quantity = 1;
                row.firstStepId = step.id;
                partRow[ps.partId] = rows.size();
                rows.push_back(std::move(row));
            } else if (rows[it->second].firstStepId.empty()) {
                rows[it->second].firstStepId = step.id;
            }
        }
    }
    return rows;
}

std::vector<BopRow> PresentationEngine::GenerateBop(const PresentationDocument& doc) {
    std::vector<BopRow> rows;
    rows.reserve(doc.steps.size());
    for (std::size_t i = 0; i < doc.steps.size(); ++i) {
        const auto& s = doc.steps[i];
        BopRow row;
        row.stepNumber = static_cast<int>(i + 1);
        row.stepId = s.id;
        row.title = s.title;
        row.instruction = s.instructionText;
        row.durationSec = s.durationSec;

        std::ostringstream tools;
        for (std::size_t k = 0; k < s.tools.size(); ++k) {
            if (k > 0) tools << "; ";
            tools << (s.tools[k].isFixture ? "[Fixture] " : "") << s.tools[k].name;
            if (!s.tools[k].sizeOrRating.empty()) tools << " (" << s.tools[k].sizeOrRating << ")";
        }
        row.toolsAndFixtures = tools.str();

        std::ostringstream torques;
        for (std::size_t k = 0; k < s.torqueSpecs.size(); ++k) {
            if (k > 0) torques << "; ";
            torques << s.torqueSpecs[k].fastenerId << ": "
                    << std::fixed << std::setprecision(1) << s.torqueSpecs[k].valueNm << " Nm";
        }
        row.torqueSpecs = torques.str();

        std::ostringstream cons;
        for (std::size_t k = 0; k < s.consumables.size(); ++k) {
            if (k > 0) cons << "; ";
            cons << s.consumables[k].name;
            if (!s.consumables[k].quantity.empty()) cons << " (" << s.consumables[k].quantity << ")";
        }
        row.consumables = cons.str();

        rows.push_back(std::move(row));
    }
    return rows;
}

} // namespace spark3d::presentation
