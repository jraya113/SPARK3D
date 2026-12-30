#include "spark3d/bim/worksharing_sync.hpp"

#include "spark3d/bim/part_form.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace spark3d::bim {

namespace {

using json = nlohmann::json;

const char* OpKindToString(WorksharingOpKind kind) {
    switch (kind) {
    case WorksharingOpKind::AddElement:     return "add_element";
    case WorksharingOpKind::ModifyElement:  return "modify_element";
    case WorksharingOpKind::DeleteElement:  return "delete_element";
    case WorksharingOpKind::ClaimWorkset:   return "claim_workset";
    case WorksharingOpKind::ReleaseWorkset: return "release_workset";
    }
    return "modify_element";
}

WorksharingOpKind StringToOpKind(const std::string& s) {
    if (s == "add_element")     return WorksharingOpKind::AddElement;
    if (s == "modify_element")  return WorksharingOpKind::ModifyElement;
    if (s == "delete_element")  return WorksharingOpKind::DeleteElement;
    if (s == "claim_workset")   return WorksharingOpKind::ClaimWorkset;
    if (s == "release_workset") return WorksharingOpKind::ReleaseWorkset;
    return WorksharingOpKind::ModifyElement;
}

json ElementToJson(const IfcElement& el) {
    json j;
    j["globalId"] = el.globalId;
    j["name"] = el.name;
    j["type"] = static_cast<int>(el.type);
    j["discipline"] = static_cast<int>(el.discipline);
    j["levelGlobalId"] = el.levelGlobalId;
    j["hostGlobalId"] = el.hostGlobalId;
    j["materialName"] = el.materialName;
    j["familyTypeId"] = el.familyTypeId;
    j["phase"] = static_cast<int>(el.phase);
    j["boundsMin"] = {el.bounds.min.x, el.bounds.min.y, el.bounds.min.z};
    j["boundsMax"] = {el.bounds.max.x, el.bounds.max.y, el.bounds.max.z};
    j["properties"] = el.properties;
    if (el.form) {
        j["form"] = TextOf(*el.form);
    }
    if (el.shape) {
        auto points = json::array();
        for (const auto& p : el.shape->points) {
            points.push_back({p.x, p.y, p.z});
        }
        j["shape"] = {{"points", points}, {"triangles", el.shape->triangles}};
    }
    return j;
}

/// Nothing when a triangle has a point that is not there
std::shared_ptr<const ElementMesh> ShapeFromJson(const json& j) {
    ElementMesh mesh;
    for (const auto& p : j.at("points")) {
        mesh.points.push_back({p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>()});
    }
    mesh.triangles = j.at("triangles").get<std::vector<std::array<std::uint32_t, 3>>>();
    for (const auto& triangle : mesh.triangles) {
        for (const auto corner : triangle) {
            if (corner >= mesh.points.size()) {
                return nullptr;
            }
        }
    }
    return std::make_shared<const ElementMesh>(std::move(mesh));
}

IfcElement ElementFromJson(const json& j) {
    IfcElement el;
    el.globalId = j.value("globalId", "");
    el.name = j.value("name", "");
    el.type = static_cast<IfcElementType>(j.value("type", static_cast<int>(IfcElementType::Generic)));
    el.discipline = static_cast<IfcDiscipline>(j.value("discipline", static_cast<int>(IfcDiscipline::Architecture)));
    el.levelGlobalId = j.value("levelGlobalId", "");
    el.hostGlobalId = j.value("hostGlobalId", "");
    el.materialName = j.value("materialName", "");
    el.familyTypeId = j.value("familyTypeId", "");
    el.phase = static_cast<BimPhase>(j.value("phase", static_cast<int>(BimPhase::NewConstruction)));
    if (j.contains("boundsMin") && j["boundsMin"].is_array() && j["boundsMin"].size() == 3) {
        el.bounds.min = {j["boundsMin"][0].get<double>(), j["boundsMin"][1].get<double>(), j["boundsMin"][2].get<double>()};
    }
    if (j.contains("boundsMax") && j["boundsMax"].is_array() && j["boundsMax"].size() == 3) {
        el.bounds.max = {j["boundsMax"][0].get<double>(), j["boundsMax"][1].get<double>(), j["boundsMax"][2].get<double>()};
    }
    if (j.contains("properties") && j["properties"].is_object()) {
        for (const auto& [k, v] : j["properties"].items()) {
            if (v.is_string()) {
                el.properties[k] = v.get<std::string>();
            }
        }
    }
    if (j.contains("shape")) {
        el.shape = ShapeFromJson(j["shape"]);
    }
    if (j.contains("form")) {
        el.form = FormFrom(j["form"].get<std::map<std::string, std::string>>());
        if (el.form && !ProblemOfForm(el.type, *el.form).empty()) {
            el.form.reset();
        }
        if (el.form) {
            el.form->box = el.bounds;
        }
    }
    return el;
}

bool VecNear(const Vec3& a, const Vec3& b, double tol) {
    return std::abs(a.x - b.x) <= tol &&
           std::abs(a.y - b.y) <= tol &&
           std::abs(a.z - b.z) <= tol;
}

bool ShapesEqual(const IfcElement& a, const IfcElement& b) {
    if (!a.shape || !b.shape || a.shape == b.shape) {
        return a.shape == b.shape;
    }
    return a.shape->triangles == b.shape->triangles &&
           std::equal(a.shape->points.begin(), a.shape->points.end(), b.shape->points.begin(), b.shape->points.end(),
                      [](const Vec3& p, const Vec3& q) { return VecNear(p, q, 1e-9); });
}

bool ElementsEqual(const IfcElement& a, const IfcElement& b, double tol) {
    return a.name == b.name &&
           a.type == b.type &&
           a.discipline == b.discipline &&
           a.levelGlobalId == b.levelGlobalId &&
           a.hostGlobalId == b.hostGlobalId &&
           a.materialName == b.materialName &&
           a.familyTypeId == b.familyTypeId &&
           a.phase == b.phase &&
           VecNear(a.bounds.min, b.bounds.min, tol) &&
           VecNear(a.bounds.max, b.bounds.max, tol) &&
           a.properties == b.properties &&
           ShapesEqual(a, b);
}

void UpsertElement(IfcDocument& doc, const IfcElement& el) {
    if (doc.FindElement(el.globalId)) {
        doc.RemoveElement(el.globalId);
    }
    doc.AddElement(el);
}

std::map<std::string, IfcElement> IndexElements(const IfcDocument& doc) {
    std::map<std::string, IfcElement> out;
    for (const auto& el : doc.Elements()) {
        out[el.globalId] = el;
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// WorksharingOpLog
// ---------------------------------------------------------------------------

WorksharingOp& WorksharingOpLog::Append(WorksharingOp op) {
    if (op.seq == 0) {
        op.seq = nextSeq_++;
    } else if (op.seq >= nextSeq_) {
        nextSeq_ = op.seq + 1;
    }
    ops_.push_back(std::move(op));
    return ops_.back();
}

void WorksharingOpLog::Clear() {
    ops_.clear();
    nextSeq_ = 1;
}

std::string WorksharingOpLog::ToJsonl() const {
    std::ostringstream out;
    for (const auto& op : ops_) {
        json j;
        j["seq"] = op.seq;
        j["ts"] = op.timestampIso;
        j["author"] = op.author;
        j["workset"] = op.workset;
        j["kind"] = OpKindToString(op.kind);
        j["elementId"] = op.elementId;
        j["summary"] = op.summary;
        if (op.payload.has_value()) {
            j["payload"] = ElementToJson(*op.payload);
        }
        out << j.dump() << "\n";
    }
    return out.str();
}

Result<WorksharingOpLog> WorksharingOpLog::FromJsonl(const std::string& jsonl) {
    WorksharingOpLog log;
    std::istringstream iss(jsonl);
    std::string line;
    std::size_t lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        if (line.empty()) continue;
        // Skip whitespace-only lines
        if (line.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        try {
            const json j = json::parse(line);
            WorksharingOp op;
            op.seq = j.value("seq", static_cast<std::uint64_t>(0));
            op.timestampIso = j.value("ts", "");
            op.author = j.value("author", "");
            op.workset = j.value("workset", "");
            op.kind = StringToOpKind(j.value("kind", "modify_element"));
            op.elementId = j.value("elementId", "");
            op.summary = j.value("summary", "");
            if (j.contains("payload") && j["payload"].is_object()) {
                op.payload = ElementFromJson(j["payload"]);
            }
            log.Append(std::move(op));
        } catch (const std::exception& ex) {
            return Result<WorksharingOpLog>::Failure(
                "Invalid JSONL at line " + std::to_string(lineNo) + ": " + ex.what());
        }
    }
    return Result<WorksharingOpLog>::Success(std::move(log));
}

Result<bool> WorksharingOpLog::SaveJsonl(const std::filesystem::path& path) const {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return Result<bool>::Failure("Failed to open op-log for write: " + PathText(path));
    }
    ofs << ToJsonl();
    return Result<bool>::Success(true);
}

Result<WorksharingOpLog> WorksharingOpLog::LoadJsonl(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return Result<WorksharingOpLog>::Failure("Failed to open op-log for read: " + PathText(path));
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return FromJsonl(ss.str());
}

std::size_t WorksharingOpLog::ReplayOnto(
    IfcDocument& doc,
    BimWorksetManager* worksets,
    std::uint64_t afterSequence) const {
    std::size_t applied = 0;
    for (const auto& op : ops_) {
        if (op.seq <= afterSequence) continue;
        switch (op.kind) {
        case WorksharingOpKind::AddElement:
        case WorksharingOpKind::ModifyElement:
            if (op.payload.has_value()) {
                UpsertElement(doc, *op.payload);
                ++applied;
            }
            break;
        case WorksharingOpKind::DeleteElement:
            if (doc.RemoveElement(op.elementId)) {
                ++applied;
            }
            break;
        case WorksharingOpKind::ClaimWorkset:
            if (worksets != nullptr && worksets->CheckoutWorkset(op.workset, op.author)) {
                ++applied;
            }
            break;
        case WorksharingOpKind::ReleaseWorkset:
            if (worksets != nullptr && worksets->RelinquishWorkset(op.workset, op.author)) {
                ++applied;
            }
            break;
        }
    }
    return applied;
}

// ---------------------------------------------------------------------------
// WorksharingMerger
// ---------------------------------------------------------------------------

MergeResult WorksharingMerger::ThreeWayMerge(
    const IfcDocument& base,
    const IfcDocument& ours,
    const IfcDocument& theirs,
    double geometryToleranceM) {
    MergeResult res;
    res.mergedDocument = base;

    const auto baseMap = IndexElements(base);
    const auto oursMap = IndexElements(ours);
    const auto theirsMap = IndexElements(theirs);

    std::set<std::string> allIds;
    for (const auto& [id, _] : baseMap)   allIds.insert(id);
    for (const auto& [id, _] : oursMap)   allIds.insert(id);
    for (const auto& [id, _] : theirsMap) allIds.insert(id);

    for (const auto& id : allIds) {
        const auto bIt = baseMap.find(id);
        const auto oIt = oursMap.find(id);
        const auto tIt = theirsMap.find(id);
        const bool inB = bIt != baseMap.end();
        const bool inO = oIt != oursMap.end();
        const bool inT = tIt != theirsMap.end();

        if (!inB) {
            if (inO && !inT) {
                UpsertElement(res.mergedDocument, oIt->second);
                ++res.addedFromOurs;
            } else if (!inO && inT) {
                UpsertElement(res.mergedDocument, tIt->second);
                ++res.addedFromTheirs;
            } else if (inO && inT) {
                if (ElementsEqual(oIt->second, tIt->second, geometryToleranceM)) {
                    UpsertElement(res.mergedDocument, oIt->second);
                    ++res.addedFromOurs;
                } else {
                    UpsertElement(res.mergedDocument, oIt->second);
                    res.conflicts.push_back({
                        id,
                        oIt->second.name,
                        "Added differently in both branches",
                        std::nullopt,
                        oIt->second,
                        tIt->second,
                    });
                }
            }
            continue;
        }

        // Present in base
        if (!inO && !inT) {
            res.mergedDocument.RemoveElement(id);
            ++res.deletedCount;
        } else if (!inO && inT) {
            if (ElementsEqual(bIt->second, tIt->second, geometryToleranceM)) {
                res.mergedDocument.RemoveElement(id);
                ++res.deletedCount;
            } else {
                // Deleted in ours, modified in theirs -> conflict
                UpsertElement(res.mergedDocument, tIt->second);
                res.conflicts.push_back({
                    id,
                    tIt->second.name,
                    "Deleted locally but modified remotely",
                    bIt->second,
                    std::nullopt,
                    tIt->second,
                });
            }
        } else if (inO && !inT) {
            if (ElementsEqual(bIt->second, oIt->second, geometryToleranceM)) {
                res.mergedDocument.RemoveElement(id);
                ++res.deletedCount;
            } else {
                // Modified in ours, deleted in theirs -> conflict
                UpsertElement(res.mergedDocument, oIt->second);
                res.conflicts.push_back({
                    id,
                    oIt->second.name,
                    "Modified locally but deleted remotely",
                    bIt->second,
                    oIt->second,
                    std::nullopt,
                });
            }
        } else {
            // Present in base, ours, and theirs
            const bool oursChanged = !ElementsEqual(bIt->second, oIt->second, geometryToleranceM);
            const bool theirsChanged = !ElementsEqual(bIt->second, tIt->second, geometryToleranceM);
            if (!oursChanged && !theirsChanged) {
                continue;
            } else if (oursChanged && !theirsChanged) {
                UpsertElement(res.mergedDocument, oIt->second);
                ++res.modifiedFromOurs;
            } else if (!oursChanged && theirsChanged) {
                UpsertElement(res.mergedDocument, tIt->second);
                ++res.modifiedFromTheirs;
            } else if (ElementsEqual(oIt->second, tIt->second, geometryToleranceM)) {
                UpsertElement(res.mergedDocument, oIt->second);
                ++res.modifiedFromOurs;
            } else {
                UpsertElement(res.mergedDocument, oIt->second);
                res.conflicts.push_back({
                    id,
                    oIt->second.name,
                    "Modified differently in both branches",
                    bIt->second,
                    oIt->second,
                    tIt->second,
                });
            }
        }
    }

    return res;
}

bool WorksharingMerger::ResolveConflict(
    MergeResult& result,
    const std::string& elementId,
    ConflictResolution resolution) {
    const auto it = std::find_if(
        result.conflicts.begin(),
        result.conflicts.end(),
        [&](const MergeConflict& c) { return c.elementId == elementId; });
    if (it == result.conflicts.end()) {
        return false;
    }

    switch (resolution) {
    case ConflictResolution::KeepOurs:
        if (it->oursElement.has_value()) {
            UpsertElement(result.mergedDocument, *it->oursElement);
        } else {
            result.mergedDocument.RemoveElement(elementId);
        }
        break;
    case ConflictResolution::TakeTheirs:
        if (it->theirsElement.has_value()) {
            UpsertElement(result.mergedDocument, *it->theirsElement);
        } else {
            result.mergedDocument.RemoveElement(elementId);
        }
        break;
    case ConflictResolution::KeepBothRenameTheirs:
        if (it->oursElement.has_value()) {
            UpsertElement(result.mergedDocument, *it->oursElement);
        }
        if (it->theirsElement.has_value()) {
            IfcElement copy = *it->theirsElement;
            copy.globalId = copy.globalId + "_REMOTE";
            copy.name = copy.name + " (Remote)";
            UpsertElement(result.mergedDocument, copy);
        }
        break;
    }

    result.conflicts.erase(it);
    return true;
}

} // namespace spark3d::bim
