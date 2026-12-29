#include "spark3d/presentation/presentation_engine.hpp"

#include "spark3d/io/detail/pdf_file.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/process/process_runner.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <NCollection_List.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <hpdf.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <random>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::presentation {

namespace {

using json = nlohmann::json;

/// True when the solids share volume. Parts that only touch, such as a pin sliding in its
/// hole, share none.
bool Overlap(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    NCollection_List<TopoDS_Shape> objects;
    objects.Append(a);
    NCollection_List<TopoDS_Shape> tools;
    tools.Append(b);
    BRepAlgoAPI_Common common;
    common.SetArguments(objects);
    common.SetTools(tools);
    common.SetNonDestructive(true); // The document uses these shapes too.
    common.Build();
    if (!common.IsDone()) {
        return true; // Unknown, so assume that the part is blocked.
    }
    GProp_GProps volume;
    GProp_GProps area;
    BRepGProp::VolumeProperties(common.Shape(), volume);
    BRepGProp::SurfaceProperties(common.Shape(), area);
    // Faces in contact can share a sliver as thin as the modelling tolerance. Twice the
    // volume over the area is the thickness of such a sliver.
    constexpr double kMinDepthMm = 1.0e-4;
    return area.Mass() > 0.0 && 2.0 * std::abs(volume.Mass()) / area.Mass() > kMinDepthMm;
}

kernel::Result<CollisionResult> MeasureClearance(
    const TopoDS_Shape& moving,
    const TopoDS_Shape& obstacle,
    const std::string& movingPartId,
    const std::string& obstaclePartId,
    double clearanceThreshold) {
    if (moving.IsNull() || obstacle.IsNull()) {
        return kernel::Result<CollisionResult>::Failure("CheckClearance: null input shape");
    }
    try {
        BRepExtrema_DistShapeShape distCalc(moving, obstacle);
        distCalc.Perform();
        if (!distCalc.IsDone() || distCalc.NbSolution() == 0) {
            return kernel::Result<CollisionResult>::Failure(
                "CheckClearance: BRepExtrema_DistShapeShape found no solution");
        }
        CollisionResult res;
        res.minClearance = distCalc.Value();
        res.movingPartId = movingPartId;
        res.obstaclePartId = obstaclePartId;
        constexpr double kContactTolMm = 1.0e-5;
        const bool meets = res.minClearance <= kContactTolMm;
        const bool overlaps = meets && Overlap(moving, obstacle);
        res.isContact = meets && !overlaps;
        res.hasCollision = overlaps || (clearanceThreshold > 0.0 &&
                                        res.minClearance < clearanceThreshold - kContactTolMm);

        const gp_Pnt p1 = distCalc.PointOnShape1(1);
        const gp_Pnt p2 = distCalc.PointOnShape2(1);
        res.nearestPointOnMoving = {p1.X(), p1.Y(), p1.Z()};
        res.nearestPointOnObstacle = {p2.X(), p2.Y(), p2.Z()};

        std::ostringstream oss;
        if (res.hasCollision) {
            oss << "Interference between '" << movingPartId << "' and '" << obstaclePartId
                << "' (clearance=" << res.minClearance << " mm)";
        } else if (res.isContact) {
            oss << "Contact without overlap between '" << movingPartId << "' and '"
                << obstaclePartId << "'";
        } else {
            oss << "Clear between '" << movingPartId << "' and '" << obstaclePartId
                << "' (clearance=" << res.minClearance << " mm)";
        }
        res.message = oss.str();
        return kernel::Result<CollisionResult>::Success(std::move(res));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<CollisionResult>::Failure(
            std::string("CheckClearance failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

/// A part prepared once for many clearance checks.
struct SweepPart {
    TopoDS_Shape shape;
    Bnd_Box box;
};

SweepPart MakeSweepPart(const kernel::Shape& shape) {
    SweepPart part;
    part.shape = kernel::OcctShape(shape);
    if (!part.shape.IsNull()) {
        BRepBndLib::Add(part.shape, part.box);
    }
    return part;
}

gp_Trsf Translation(const gp_Vec& offset) {
    gp_Trsf trsf;
    trsf.SetTranslation(offset);
    return trsf;
}

/// True when the boxes are further apart than `clearance`, so the parts must be as well.
bool BoxesClear(const Bnd_Box& a, const Bnd_Box& b, double clearance) {
    return a.IsVoid() || b.IsVoid() || a.Distance(b) > clearance;
}

bool IsCancelled(const std::atomic<bool>* cancelToken) {
    return cancelToken != nullptr && cancelToken->load();
}

/// True when `moving` runs into `obstacle` at any sampled position along `sweep`.
bool SweepIsBlocked(
    const SweepPart& moving,
    const SweepPart& obstacle,
    const gp_Vec& sweep,
    int samples,
    const std::atomic<bool>* cancelToken) {
    constexpr double kContactMm = 1.0e-3;
    if (moving.shape.IsNull() || obstacle.shape.IsNull()) {
        return false;
    }
    // One box around the whole path rules out most pairs without any exact geometry.
    Bnd_Box path = moving.box.Transformed(Translation(sweep / samples));
    path.Add(moving.box.Transformed(Translation(sweep)));
    if (BoxesClear(path, obstacle.box, kContactMm)) {
        return false;
    }
    for (int i = 1; i <= samples && !IsCancelled(cancelToken); ++i) {
        const gp_Trsf trsf = Translation(sweep * (static_cast<double>(i) / samples));
        if (BoxesClear(moving.box.Transformed(trsf), obstacle.box, kContactMm)) {
            continue;
        }
        try {
            const TopoDS_Shape moved = moving.shape.Moved(TopLoc_Location(trsf));
            const auto check = MeasureClearance(moved, obstacle.shape, {}, {}, 0.0);
            if (!check || check.value.hasCollision) {
                return true; // Also when unknown, so assume that the part is blocked.
            }
        } catch (const Standard_Failure&) {
            return true; // Unknown, so assume that the part is blocked.
        }
    }
    return false;
}

json Vec3ToJson(const kernel::Vec3& v) {
    return json::array({v.x, v.y, v.z});
}

kernel::Vec3 JsonToVec3(const json& j) {
    if (!j.is_array() || j.size() < 3) {
        return {};
    }
    return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
}

json DocToJson(const PresentationDocument& doc) {
    json j;
    j["id"] = doc.id;
    j["title"] = doc.title;
    j["revision"] = doc.revision;

    json catalog = json::array();
    for (const auto& p : doc.partCatalog) {
        catalog.push_back({
            {"partId", p.partId},
            {"partName", p.partName},
            {"partNumber", p.partNumber},
            {"material", p.material},
            {"quantity", p.quantity},
        });
    }
    j["partCatalog"] = catalog;

    json steps = json::array();
    for (const auto& s : doc.steps) {
        json sj;
        sj["id"] = s.id;
        sj["orderIndex"] = s.orderIndex;
        sj["title"] = s.title;
        sj["instructionText"] = s.instructionText;
        sj["durationSec"] = s.durationSec;
        sj["camera"] = {
            {"position", s.camera.position},
            {"focalPoint", s.camera.focalPoint},
            {"viewUp", s.camera.viewUp},
        };

        json pstates = json::array();
        for (const auto& ps : s.partStates) {
            json path = json::array();
            for (const auto& k : ps.transformPath) {
                path.push_back({
                    {"timeSec", k.timeSec},
                    {"translation", Vec3ToJson(k.translation)},
                    {"rotationDeg", Vec3ToJson(k.rotationDeg)},
                });
            }
            pstates.push_back({
                {"partId", ps.partId},
                {"visible", ps.visible},
                {"explosionDirection", Vec3ToJson(ps.explosionDirection)},
                {"explosionDistance", ps.explosionDistance},
                {"transformPath", path},
            });
        }
        sj["partStates"] = pstates;

        json callouts = json::array();
        for (const auto& c : s.callouts) {
            callouts.push_back({
                {"id", c.id},
                {"partId", c.partId},
                {"anchor", Vec3ToJson(c.anchor)},
                {"arrowTip", Vec3ToJson(c.arrowTip)},
                {"label", c.label},
            });
        }
        sj["callouts"] = callouts;

        json torques = json::array();
        for (const auto& t : s.torqueSpecs) {
            torques.push_back({
                {"fastenerId", t.fastenerId},
                {"valueNm", t.valueNm},
                {"tolerancePct", t.tolerancePct},
                {"note", t.note},
            });
        }
        sj["torqueSpecs"] = torques;

        json tools = json::array();
        for (const auto& t : s.tools) {
            tools.push_back({
                {"id", t.id},
                {"name", t.name},
                {"sizeOrRating", t.sizeOrRating},
                {"isFixture", t.isFixture},
            });
        }
        sj["tools"] = tools;

        json cons = json::array();
        for (const auto& c : s.consumables) {
            cons.push_back({
                {"id", c.id},
                {"name", c.name},
                {"quantity", c.quantity},
            });
        }
        sj["consumables"] = cons;

        steps.push_back(sj);
    }
    j["steps"] = steps;
    return j;
}

PresentationDocument JsonToDoc(const json& j) {
    PresentationDocument doc;
    doc.id = j.value("id", "pres_1");
    doc.title = j.value("title", "SPARK3D Assembly Work Instructions");
    doc.revision = j.value("revision", "A");

    if (j.contains("partCatalog")) {
        for (const auto& p : j["partCatalog"]) {
            PresentationPartInfo info;
            info.partId = p.value("partId", "");
            info.partName = p.value("partName", "");
            info.partNumber = p.value("partNumber", "");
            info.material = p.value("material", "");
            info.quantity = package::WholeNumber(p, "quantity", 1);
            doc.partCatalog.push_back(std::move(info));
        }
    }

    if (j.contains("steps")) {
        for (const auto& sj : j["steps"]) {
            BuildStep s;
            s.id = sj.value("id", "");
            s.orderIndex = package::WholeNumber(sj, "orderIndex", 0);
            s.title = sj.value("title", "");
            s.instructionText = sj.value("instructionText", "");
            s.durationSec = sj.value("durationSec", 3.0);
            if (sj.contains("camera")) {
                const auto& cam = sj["camera"];
                if (cam.contains("position")) s.camera.position = cam["position"].get<std::array<double, 3>>();
                if (cam.contains("focalPoint")) s.camera.focalPoint = cam["focalPoint"].get<std::array<double, 3>>();
                if (cam.contains("viewUp")) s.camera.viewUp = cam["viewUp"].get<std::array<double, 3>>();
            }
            if (sj.contains("partStates")) {
                for (const auto& pj : sj["partStates"]) {
                    StepPartState ps;
                    ps.partId = pj.value("partId", "");
                    ps.visible = pj.value("visible", true);
                    ps.explosionDistance = pj.value("explosionDistance", 0.0);
                    if (pj.contains("explosionDirection")) ps.explosionDirection = JsonToVec3(pj["explosionDirection"]);
                    if (pj.contains("transformPath")) {
                        for (const auto& kj : pj["transformPath"]) {
                            PartTransformKey key;
                            key.timeSec = kj.value("timeSec", 0.0);
                            if (kj.contains("translation")) key.translation = JsonToVec3(kj["translation"]);
                            if (kj.contains("rotationDeg")) key.rotationDeg = JsonToVec3(kj["rotationDeg"]);
                            ps.transformPath.push_back(key);
                        }
                    }
                    s.partStates.push_back(std::move(ps));
                }
            }
            if (sj.contains("callouts")) {
                for (const auto& cj : sj["callouts"]) {
                    StepCallout c;
                    c.id = cj.value("id", "");
                    c.partId = cj.value("partId", "");
                    if (cj.contains("anchor")) c.anchor = JsonToVec3(cj["anchor"]);
                    if (cj.contains("arrowTip")) c.arrowTip = JsonToVec3(cj["arrowTip"]);
                    c.label = cj.value("label", "");
                    s.callouts.push_back(std::move(c));
                }
            }
            if (sj.contains("torqueSpecs")) {
                for (const auto& tj : sj["torqueSpecs"]) {
                    TorqueSpec t;
                    t.fastenerId = tj.value("fastenerId", "");
                    t.valueNm = tj.value("valueNm", 0.0);
                    t.tolerancePct = tj.value("tolerancePct", 5.0);
                    t.note = tj.value("note", "");
                    s.torqueSpecs.push_back(std::move(t));
                }
            }
            if (sj.contains("tools")) {
                for (const auto& tj : sj["tools"]) {
                    ToolSpec t;
                    t.id = tj.value("id", "");
                    t.name = tj.value("name", "");
                    t.sizeOrRating = tj.value("sizeOrRating", "");
                    t.isFixture = tj.value("isFixture", false);
                    s.tools.push_back(std::move(t));
                }
            }
            if (sj.contains("consumables")) {
                for (const auto& cj : sj["consumables"]) {
                    ConsumableSpec c;
                    c.id = cj.value("id", "");
                    c.name = cj.value("name", "");
                    c.quantity = cj.value("quantity", "");
                    s.consumables.push_back(std::move(c));
                }
            }
            doc.steps.push_back(std::move(s));
        }
    }
    return doc;
}

std::string Base64Encode(const std::vector<std::uint8_t>& data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2U) / 3U) * 4U);
    std::size_t i = 0;
    while (i + 3 <= data.size()) {
        const std::uint32_t n =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            (static_cast<std::uint32_t>(data[i + 1]) << 8) |
            static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(kTable[(n >> 18) & 63U]);
        out.push_back(kTable[(n >> 12) & 63U]);
        out.push_back(kTable[(n >> 6) & 63U]);
        out.push_back(kTable[n & 63U]);
        i += 3;
    }
    if (i < data.size()) {
        const std::uint32_t n =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            ((i + 1 < data.size()) ? (static_cast<std::uint32_t>(data[i + 1]) << 8) : 0U);
        out.push_back(kTable[(n >> 18) & 63U]);
        out.push_back(kTable[(n >> 12) & 63U]);
        out.push_back((i + 1 < data.size()) ? kTable[(n >> 6) & 63U] : '=');
        out.push_back('=');
    }
    return out;
}

std::string EscapeHtml(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

/// Serializes JSON so that it can sit inside an HTML <script> element. '<' only ever
/// occurs inside JSON strings, so escaping it keeps the data identical while making
/// "</script>" and "<!--" impossible. Invalid UTF-8 is replaced instead of throwing.
std::string JsonForScript(const json& j) {
    const std::string text = j.dump(-1, ' ', false, json::error_handler_t::replace);
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '<') {
            out += "\\u003c";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

/// Random value that ties the page's own script to its Content-Security-Policy.
std::string MakeCspNonce() {
    static constexpr char kHex[] = "0123456789abcdef";
    std::random_device rd;
    std::string out;
    out.reserve(32);
    for (int word = 0; word < 4; ++word) {
        const std::uint32_t bits = static_cast<std::uint32_t>(rd());
        for (int nibble = 0; nibble < 8; ++nibble) {
            out.push_back(kHex[(bits >> (nibble * 4)) & 0xFU]);
        }
    }
    return out;
}

} // namespace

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

kernel::Result<std::string> PresentationEngine::SerializeJson(const PresentationDocument& doc) {
    try {
        return kernel::Result<std::string>::Success(DocToJson(doc).dump(2));
    } catch (const std::exception& ex) {
        return kernel::Result<std::string>::Failure(
            std::string("SerializeJson failed: ") + ex.what());
    }
}

kernel::Result<PresentationDocument> PresentationEngine::DeserializeJson(
    const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        return kernel::Result<PresentationDocument>::Success(JsonToDoc(j));
    } catch (const std::exception& ex) {
        return kernel::Result<PresentationDocument>::Failure(
            std::string("DeserializeJson failed: ") + ex.what());
    }
}

kernel::Result<bool> PresentationEngine::SaveJson(
    const PresentationDocument& doc,
    const std::filesystem::path& path) {
    const auto text = SerializeJson(doc);
    if (!text) {
        return kernel::Result<bool>::Failure(text.error);
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("SaveJson: unable to open file for writing");
    }
    ofs << text.value;
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<PresentationDocument> PresentationEngine::LoadJson(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    if (!ifs) {
        return kernel::Result<PresentationDocument>::Failure("LoadJson: unable to open file");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return DeserializeJson(oss.str());
}

kernel::Result<CollisionResult> PresentationEngine::CheckClearance(
    const kernel::Shape& movingShape,
    const kernel::Shape& obstacleShape,
    const std::string& movingPartId,
    const std::string& obstaclePartId,
    double clearanceThreshold) {
    return MeasureClearance(
        kernel::OcctShape(movingShape), kernel::OcctShape(obstacleShape), movingPartId, obstaclePartId, clearanceThreshold);
}

std::vector<CollisionResult> PresentationEngine::CheckInsertionSweep(
    const kernel::Shape& movingShape,
    const std::string& movingPartId,
    const kernel::Vec3& direction,
    double distance,
    int samples,
    const std::map<std::string, kernel::Shape>& obstacles,
    double clearanceThreshold) {
    std::vector<CollisionResult> collisions;
    const double len = std::sqrt(
        direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (len <= 1.0e-9 || samples <= 0) {
        return collisions;
    }
    const double dx = direction.x / len;
    const double dy = direction.y / len;
    const double dz = direction.z / len;

    const SweepPart moving = MakeSweepPart(movingShape);
    if (moving.shape.IsNull()) {
        return collisions;
    }
    std::vector<std::pair<std::string, SweepPart>> prepared;
    prepared.reserve(obstacles.size());
    for (const auto& [obsId, obsShape] : obstacles) {
        if (obsId != movingPartId) {
            prepared.emplace_back(obsId, MakeSweepPart(obsShape));
        }
    }

    for (int i = 1; i <= samples; ++i) {
        const double d = distance * (static_cast<double>(i) / samples);
        const gp_Trsf trsf = Translation(gp_Vec(dx * d, dy * d, dz * d));
        const TopoDS_Shape moved = moving.shape.Moved(TopLoc_Location(trsf));
        const Bnd_Box movedBox = moving.box.Transformed(trsf);
        for (const auto& [obsId, obstacle] : prepared) {
            if (BoxesClear(movedBox, obstacle.box, clearanceThreshold)) {
                continue;
            }
            const auto check = MeasureClearance(
                moved, obstacle.shape, movingPartId, obsId, clearanceThreshold);
            if (check && check.value.hasCollision) {
                CollisionResult hit = check.value;
                hit.sampleDistance = d;
                collisions.push_back(std::move(hit));
            }
        }
    }
    return collisions;
}

std::vector<std::string> PresentationEngine::AutoSequenceParts(
    const std::map<std::string, kernel::Shape>& parts,
    const kernel::Vec3& extractionDirection,
    double sweepDistance,
    int samples,
    const std::atomic<bool>* cancelToken) {
    std::vector<std::string> ids;
    std::vector<SweepPart> prepared;
    ids.reserve(parts.size());
    prepared.reserve(parts.size());
    for (const auto& [id, shape] : parts) {
        if (IsCancelled(cancelToken)) {
            return {};
        }
        ids.push_back(id);
        prepared.push_back(MakeSweepPart(shape));
    }

    gp_Vec sweep(extractionDirection.x, extractionDirection.y, extractionDirection.z);
    const bool canSweep = sweep.Magnitude() > 1.0e-9 && samples > 0;
    if (canSweep) {
        sweep = sweep.Normalized() * sweepDistance;
    }

    // Whether one part blocks another does not depend on which other parts remain, so each
    // pair is measured at most once.
    enum class Blocked : char { Unknown, No, Yes };
    const std::size_t count = ids.size();
    std::vector<Blocked> known(count * count, Blocked::Unknown);
    const auto isBlockedBy = [&](std::size_t moving, std::size_t obstacle) {
        Blocked& entry = known[moving * count + obstacle];
        if (entry == Blocked::Unknown) {
            const bool hit =
                canSweep && SweepIsBlocked(prepared[moving], prepared[obstacle], sweep, samples, cancelToken);
            entry = hit ? Blocked::Yes : Blocked::No;
        }
        return entry == Blocked::Yes;
    };

    std::vector<std::size_t> remaining;
    remaining.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        remaining.push_back(i);
    }
    std::vector<std::string> sequence;
    sequence.reserve(count);
    while (!remaining.empty()) {
        auto chosen = std::find_if(remaining.begin(), remaining.end(), [&](std::size_t candidate) {
            return std::none_of(remaining.begin(), remaining.end(), [&](std::size_t other) {
                return other != candidate && !IsCancelled(cancelToken) && isBlockedBy(candidate, other);
            });
        });
        if (IsCancelled(cancelToken)) {
            return {};
        }
        if (chosen == remaining.end()) {
            // Fall back to first remaining part if all paths remain blocked.
            chosen = remaining.begin();
        }
        sequence.push_back(ids[*chosen]);
        remaining.erase(chosen);
    }
    return sequence;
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

kernel::Result<bool> PresentationEngine::ExportInteractiveHtml(
    const PresentationDocument& doc,
    const io::AssemblyDocument& assembly,
    const std::filesystem::path& path,
    double linearDeflection) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }

    // Export assembly GLB into a temp file and embed as base64 so the HTML is 100% standalone.
    std::filesystem::path tempGlb = path;
    tempGlb.replace_extension();
    tempGlb += "_tmp.glb";
    std::string glbB64;
    const auto glbRes = io::IoPipeline::ExportGltf(assembly, tempGlb, {linearDeflection});
    if (glbRes && std::filesystem::exists(tempGlb)) {
        std::ifstream ifs(tempGlb, std::ios::binary | std::ios::ate);
        const auto sz = static_cast<std::size_t>(ifs.tellg());
        ifs.seekg(0, std::ios::beg);
        std::vector<std::uint8_t> bytes(sz);
        ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
        glbB64 = Base64Encode(bytes);
        std::error_code ec;
        std::filesystem::remove(tempGlb, ec);
    }

    const auto mbom = GenerateMbom(doc);
    const auto bop = GenerateBop(doc);
    const json docJson = DocToJson(doc);
    const std::string nonce = MakeCspNonce();

    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportInteractiveHtml: failed to open output file");
    }

    ofs << "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"UTF-8\">\n"
        << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        << "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; "
        << "style-src 'unsafe-inline'; script-src 'nonce-" << nonce
        << "'; base-uri 'none'; form-action 'none'\">\n"
        << "<title>" << EscapeHtml(doc.title) << "</title>\n"
        << "<style>body{font-family:system-ui,sans-serif;margin:0;background:#0f172a;color:#f8fafc;}"
        << "header{padding:14px 20px;background:#1e293b;display:flex;justify-content:space-between;align-items:center;}"
        << "main{padding:16px;max-width:1200px;margin:auto;}"
        << ".card{background:#1e293b;border-radius:10px;padding:16px;margin-bottom:14px;}"
        << "button{background:#2563eb;color:#fff;border:0;border-radius:8px;padding:10px 16px;margin-right:8px;font-weight:600;cursor:pointer;}"
        << "table{width:100%;border-collapse:collapse;font-size:13px;}th,td{padding:8px;border-bottom:1px solid #334155;text-align:left;}</style>\n"
        << "</head><body>\n"
        << "<header><div><strong>" << EscapeHtml(doc.title) << "</strong> (Rev " << EscapeHtml(doc.revision) << ")</div>"
        << "<div>Model data (GLB): " << (glbB64.empty() ? "none" : "embedded, not displayed") << "</div></header>\n"
        << "<main>\n"
        << "<div class=\"card\"><h3>Step-by-Step Instructions</h3>"
        << "<div id=\"stepView\"></div><div style=\"margin-top:12px;\">"
        << "<button id=\"prevBtn\">Prev</button>"
        << "<button id=\"nextBtn\">Next</button>"
        << "<span id=\"stepCounter\"></span></div></div>\n";

    ofs << "<div class=\"card\"><h3>MBOM</h3><table><tr><th>#</th><th>Part ID</th><th>Name</th><th>Material</th><th>Qty</th><th>First Step</th></tr>";
    for (const auto& r : mbom) {
        ofs << "<tr><td>" << r.itemNo << "</td><td>" << EscapeHtml(r.partId)
            << "</td><td>" << EscapeHtml(r.name) << "</td><td>" << EscapeHtml(r.material)
            << "</td><td>" << r.quantity << "</td><td>" << EscapeHtml(r.firstStepId) << "</td></tr>";
    }
    ofs << "</table></div>\n";

    ofs << "<div class=\"card\"><h3>Bill of Process (BOP)</h3><table><tr><th>Step</th><th>Title</th><th>Tools/Fixtures</th><th>Torque</th><th>Consumables</th></tr>";
    for (const auto& r : bop) {
        ofs << "<tr><td>" << r.stepNumber << "</td><td>" << EscapeHtml(r.title)
            << "</td><td>" << EscapeHtml(r.toolsAndFixtures) << "</td><td>" << EscapeHtml(r.torqueSpecs)
            << "</td><td>" << EscapeHtml(r.consumables) << "</td></tr>";
    }
    ofs << "</table></div>\n</main>\n"
        << "<script nonce=\"" << nonce << "\">\n"
        << "const SPARK3D_PRESENTATION = " << JsonForScript(docJson) << ";\n"
        << "const SPARK3D_GLB_BASE64 = \"" << glbB64 << "\";\n"
        << "let idx = 0;\n"
        << "function renderStep(){const s=SPARK3D_PRESENTATION.steps;const el=document.getElementById('stepView');"
        << "if(!s.length){el.textContent='No steps.';return;}const c=s[idx];"
        << "const h=document.createElement('h4');h.textContent=c.title;"
        << "const p=document.createElement('p');p.textContent=c.instructionText;"
        << "el.replaceChildren(h,p);"
        << "document.getElementById('stepCounter').textContent=(idx+1)+' / '+s.length;}\n"
        << "function nextStep(){if(idx+1<SPARK3D_PRESENTATION.steps.length){idx++;renderStep();}}\n"
        << "function prevStep(){if(idx>0){idx--;renderStep();}}\n"
        << "document.getElementById('prevBtn').addEventListener('click',prevStep);\n"
        << "document.getElementById('nextBtn').addEventListener('click',nextStep);\n"
        << "renderStep();\n</script></body></html>\n";
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<bool> PresentationEngine::ExportWorkInstructionPdf(
    const PresentationDocument& doc,
    const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    HPDF_Doc pdf = HPDF_New(nullptr, nullptr);
    if (!pdf) {
        return kernel::Result<bool>::Failure("ExportWorkInstructionPdf: HPDF_New failed");
    }
    HPDF_Font bold = HPDF_GetFont(pdf, "Helvetica-Bold", nullptr);
    HPDF_Font regular = HPDF_GetFont(pdf, "Helvetica", nullptr);

    auto addHeader = [&](HPDF_Page page, const std::string& heading) {
        const float ph = HPDF_Page_GetHeight(page);
        HPDF_Page_BeginText(page);
        HPDF_Page_SetFontAndSize(page, bold, 16);
        HPDF_Page_SetRGBFill(page, 0.08f, 0.14f, 0.24f);
        HPDF_Page_TextOut(page, 40.0f, ph - 48.0f, heading.c_str());
        HPDF_Page_SetFontAndSize(page, regular, 10);
        HPDF_Page_TextOut(page, 40.0f, ph - 66.0f, ("Rev " + doc.revision).c_str());
        HPDF_Page_EndText(page);
    };

    // Cover + MBOM page
    HPDF_Page cover = HPDF_AddPage(pdf);
    HPDF_Page_SetSize(cover, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
    addHeader(cover, doc.title + " - MBOM");

    float y = HPDF_Page_GetHeight(cover) - 100.0f;
    HPDF_Page_BeginText(cover);
    HPDF_Page_SetFontAndSize(cover, regular, 10);
    for (const auto& row : GenerateMbom(doc)) {
        const std::string line =
            std::to_string(row.itemNo) + ". " + row.name + " [" + row.partId + "]  Qty: " +
            std::to_string(row.quantity) + "  Mat: " + row.material;
        HPDF_Page_TextOut(cover, 40.0f, y, line.c_str());
        y -= 16.0f;
        if (y < 60.0f) {
            break;
        }
    }
    HPDF_Page_EndText(cover);

    // One page per build step
    for (const auto& bop : GenerateBop(doc)) {
        HPDF_Page page = HPDF_AddPage(pdf);
        HPDF_Page_SetSize(page, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
        addHeader(page, "Step " + std::to_string(bop.stepNumber) + ": " + bop.title);

        float sy = HPDF_Page_GetHeight(page) - 104.0f;
        HPDF_Page_BeginText(page);
        HPDF_Page_SetFontAndSize(page, regular, 11);
        HPDF_Page_TextOut(page, 40.0f, sy, ("Action: " + bop.instruction).c_str());
        sy -= 22.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Tools / Fixtures: " + (bop.toolsAndFixtures.empty() ? "None" : bop.toolsAndFixtures)).c_str());
        sy -= 18.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Torque Specs: " + (bop.torqueSpecs.empty() ? "None" : bop.torqueSpecs)).c_str());
        sy -= 18.0f;
        HPDF_Page_TextOut(page, 40.0f, sy, ("Consumables: " + (bop.consumables.empty() ? "None" : bop.consumables)).c_str());
        HPDF_Page_EndText(page);
    }

    const bool saved = io::detail::SavePdf(pdf, path);
    HPDF_Free(pdf);
    return saved
               ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportWorkInstructionPdf: failed to write file");
}

kernel::Result<bool> PresentationEngine::ExportStepVideo(
    const PresentationDocument&,
    const std::filesystem::path& framesDir,
    const std::filesystem::path& outputPath,
    const VideoExportOptions& options) {
    if (!std::filesystem::exists(framesDir)) {
        return kernel::Result<bool>::Failure("ExportStepVideo: frames directory not found");
    }
    const std::string exe = options.ffmpegExe.empty() ? "ffmpeg" : process::PathToUtf8(options.ffmpegExe);
    const std::string codec = (options.format == "webm") ? "libvpx-vp9" : "libx264";
    const std::string pattern = process::PathToUtf8(framesDir / "frame_%04d.png");
    const std::vector<std::string> argv{
        exe,
        "-y",
        "-framerate", std::to_string(options.fps),
        "-i", pattern,
        "-vf", "scale=" + std::to_string(options.width) + ":" + std::to_string(options.height),
        "-c:v", codec,
        "-pix_fmt", "yuv420p",
        process::PathToUtf8(outputPath),
    };
    const int rc = process::RunProcess(argv);
    if (rc != 0) {
        return kernel::Result<bool>::Failure(
            "ExportStepVideo: ffmpeg exited with code " + std::to_string(rc) +
            " (ensure ffmpeg is installed on PATH)");
    }
    return kernel::Result<bool>::Success(true);
}

} // namespace spark3d::presentation
