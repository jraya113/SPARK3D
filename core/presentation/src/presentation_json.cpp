// Work instructions as files.
#include "spark3d/presentation/presentation_engine.hpp"

#include "presentation_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <array>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <array>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::presentation {

using json = nlohmann::json;

namespace {

json Vec3ToJson(const kernel::Vec3& v) {
    return json::array({v.x, v.y, v.z});
}

kernel::Vec3 JsonToVec3(const json& j) {
    if (!j.is_array() || j.size() < 3) {
        return {};
    }
    return {j[0].get<double>(), j[1].get<double>(), j[2].get<double>()};
}

PresentationDocument JsonToDoc(const json& j) {
    PresentationDocument doc;
    doc.id = j.value("id", "pres_1");
    doc.title = j.value("title", "Spark Designer Assembly Work Instructions");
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

} // namespace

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

} // namespace spark3d::presentation
