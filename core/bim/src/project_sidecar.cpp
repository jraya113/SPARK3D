#include "spark3d/bim/project_sidecar.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

namespace spark3d::bim {

using json = nlohmann::json;

ProjectSidecar ProjectSidecarIO::Capture(
    const IfcDocument& doc,
    const BimWorksetManager& worksets,
    const ProjectMetadata& meta,
    const std::vector<SavedCameraView>& cameras) {
    ProjectSidecar sc;
    sc.metadata = meta;
    sc.metadata.projectName = doc.ProjectName();
    sc.levels = doc.Levels();
    sc.grids = doc.GridLines();
    sc.familyTypes = doc.FamilyTypes();
    sc.worksets = worksets.Worksets();
    sc.activeDesignOption = worksets.ActiveDesignOption();
    sc.savedCameras = cameras;
    return sc;
}

std::string ProjectSidecarIO::SerializeJson(const ProjectSidecar& sidecar) {
    json j;
    j["schemaVersion"] = sidecar.schemaVersion;

    json mj;
    mj["projectName"] = sidecar.metadata.projectName;
    mj["clientName"] = sidecar.metadata.clientName;
    mj["address"] = sidecar.metadata.address;
    mj["drawnBy"] = sidecar.metadata.drawnBy;
    mj["checkedBy"] = sidecar.metadata.checkedBy;
    mj["revisions"] = json::array();
    for (const auto& r : sidecar.metadata.revisions) {
        mj["revisions"].push_back({
            {"revisionId", r.revisionId},
            {"description", r.description},
            {"date", r.date},
        });
    }
    j["metadata"] = mj;

    j["levels"] = json::array();
    for (const auto& l : sidecar.levels) {
        j["levels"].push_back({
            {"globalId", l.globalId},
            {"name", l.name},
            {"elevationMeters", l.elevationMeters},
        });
    }

    j["grids"] = json::array();
    for (const auto& g : sidecar.grids) {
        j["grids"].push_back({
            {"label", g.label},
            {"start", {g.start.x, g.start.y, g.start.z}},
            {"end", {g.end.x, g.end.y, g.end.z}},
        });
    }

    j["familyTypes"] = json::array();
    for (const auto& ft : sidecar.familyTypes) {
        j["familyTypes"].push_back({
            {"typeId", ft.typeId},
            {"familyName", ft.familyName},
            {"typeName", ft.typeName},
            {"category", static_cast<int>(ft.category)},
            {"materialName", ft.materialName},
            {"defaultWidthOrThicknessM", ft.defaultWidthOrThicknessM},
            {"defaultHeightOrDepthM", ft.defaultHeightOrDepthM},
            {"unitCostPerM3", ft.unitCostPerM3},
            {"fireRating", ft.fireRating},
            {"thermalRValue", ft.thermalRValue},
        });
        for (const auto& layer : ft.layers) {
            j["familyTypes"].back()["layers"].push_back({{"material", layer.material}, {"thickness", layer.thickness}});
        }
    }

    j["worksets"] = json::array();
    for (const auto& ws : sidecar.worksets) {
        j["worksets"].push_back({
            {"id", ws.id},
            {"name", ws.name},
            {"visible", ws.visible},
            {"editable", ws.editable},
            {"owner", ws.owner},
        });
    }
    j["activeDesignOption"] = sidecar.activeDesignOption;

    j["savedCameras"] = json::array();
    for (const auto& c : sidecar.savedCameras) {
        j["savedCameras"].push_back({
            {"name", c.name},
            {"position", {c.position.x, c.position.y, c.position.z}},
            {"yawDeg", c.yawDeg},
            {"pitchDeg", c.pitchDeg},
        });
    }
    return j.dump(2);
}

Result<ProjectSidecar> ProjectSidecarIO::ParseJson(const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        ProjectSidecar sc;
        sc.schemaVersion = j.value("schemaVersion", 1);

        if (j.contains("metadata")) {
            const auto& mj = j["metadata"];
            sc.metadata.projectName = mj.value("projectName", "Spark Designer BIM Project");
            sc.metadata.clientName = mj.value("clientName", "");
            sc.metadata.address = mj.value("address", "");
            sc.metadata.drawnBy = mj.value("drawnBy", "");
            sc.metadata.checkedBy = mj.value("checkedBy", "");
            if (mj.contains("revisions")) {
                for (const auto& r : mj["revisions"]) {
                    sc.metadata.revisions.push_back({
                        r.value("revisionId", ""),
                        r.value("description", ""),
                        r.value("date", ""),
                    });
                }
            }
        }

        if (j.contains("levels")) {
            for (const auto& l : j["levels"]) {
                sc.levels.push_back({
                    l.value("globalId", ""),
                    l.value("name", ""),
                    l.value("elevationMeters", 0.0),
                });
            }
        }

        if (j.contains("grids")) {
            for (const auto& g : j["grids"]) {
                IfcGridLine gl;
                gl.label = g.value("label", "");
                if (g.contains("start") && g["start"].size() == 3) {
                    gl.start = {g["start"][0], g["start"][1], g["start"][2]};
                }
                if (g.contains("end") && g["end"].size() == 3) {
                    gl.end = {g["end"][0], g["end"][1], g["end"][2]};
                }
                sc.grids.push_back(std::move(gl));
            }
        }

        if (j.contains("familyTypes")) {
            for (const auto& ftj : j["familyTypes"]) {
                IfcFamilyType ft;
                ft.typeId = ftj.value("typeId", "");
                ft.familyName = ftj.value("familyName", "");
                ft.typeName = ftj.value("typeName", "");
                ft.category = static_cast<IfcElementType>(ftj.value("category", 0));
                ft.materialName = ftj.value("materialName", "");
                ft.defaultWidthOrThicknessM = ftj.value("defaultWidthOrThicknessM", 0.20);
                ft.defaultHeightOrDepthM = ftj.value("defaultHeightOrDepthM", 3.00);
                ft.unitCostPerM3 = ftj.value("unitCostPerM3", 0.0);
                ft.fireRating = ftj.value("fireRating", "");
                ft.thermalRValue = ftj.value("thermalRValue", 0.0);
                for (const auto& layer : ftj.value("layers", json::array())) {
                    ft.layers.push_back({layer.value("material", ""), layer.value("thickness", 0.0)});
                }
                sc.familyTypes.push_back(std::move(ft));
            }
        }

        if (j.contains("worksets")) {
            for (const auto& wsj : j["worksets"]) {
                sc.worksets.push_back({
                    wsj.value("id", ""),
                    wsj.value("name", ""),
                    wsj.value("visible", true),
                    wsj.value("editable", true),
                    wsj.value("owner", ""),
                });
            }
        }
        sc.activeDesignOption = j.value("activeDesignOption", "Main Model");

        if (j.contains("savedCameras")) {
            for (const auto& cj : j["savedCameras"]) {
                SavedCameraView cam;
                cam.name = cj.value("name", "View");
                if (cj.contains("position") && cj["position"].size() == 3) {
                    cam.position = {cj["position"][0], cj["position"][1], cj["position"][2]};
                }
                cam.yawDeg = cj.value("yawDeg", 45.0);
                cam.pitchDeg = cj.value("pitchDeg", 0.0);
                sc.savedCameras.push_back(std::move(cam));
            }
        }
        return Result<ProjectSidecar>::Success(std::move(sc));
    } catch (const std::exception& ex) {
        return Result<ProjectSidecar>::Failure(std::string("Sidecar JSON parse error: ") + ex.what());
    }
}

Result<bool> ProjectSidecarIO::SaveToFile(
    const ProjectSidecar& sidecar,
    const std::filesystem::path& path) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<bool>::Failure("Failed to open sidecar file: " + PathText(path));
    }
    f << SerializeJson(sidecar);
    return f.good()
        ? Result<bool>::Success(true)
        : Result<bool>::Failure("Failed to write sidecar file: " + PathText(path));
}

Result<ProjectSidecar> ProjectSidecarIO::LoadFromFile(
    const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        return Result<ProjectSidecar>::Failure("Failed to open sidecar file: " + PathText(path));
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return ParseJson(ss.str());
}

void ProjectSidecarIO::ApplyTo(
    const ProjectSidecar& sidecar,
    IfcDocument& doc,
    BimWorksetManager& worksets) {
    if (!sidecar.metadata.projectName.empty()) {
        doc.SetProjectName(sidecar.metadata.projectName);
    }
    for (const auto& l : sidecar.levels) {
        if (!doc.UpdateLevel(l)) {
            doc.AddLevel(l);
        }
    }
    for (const auto& g : sidecar.grids) {
        doc.AddGridLine(g);
    }
    for (const auto& ft : sidecar.familyTypes) {
        if (!doc.UpdateFamilyType(ft, false)) {
            doc.AddFamilyType(ft);
        }
    }
    for (const auto& ws : sidecar.worksets) {
        worksets.AddWorkset(ws);
        worksets.SetWorksetVisible(ws.id, ws.visible);
    }
    if (!sidecar.activeDesignOption.empty()) {
        worksets.SetActiveDesignOption(sidecar.activeDesignOption);
    }
}

} // namespace spark3d::bim
