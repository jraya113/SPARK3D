#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/worksets.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

struct SavedCameraView {
    std::string name;
    Vec3 position{};
    double yawDeg = 45.0;
    double pitchDeg = 0.0;
};

struct SheetRevisionRecord {
    std::string revisionId;
    std::string description;
    std::string date;
};

struct ProjectMetadata {
    std::string projectName = "SPARK3D BIM Project";
    std::string clientName = "Client Owner";
    std::string address = "100 Main Street";
    std::string drawnBy = "SPARK3D-BIM";
    std::string checkedBy = "Lead Architect";
    std::vector<SheetRevisionRecord> revisions;
};

struct ProjectSidecar {
    int schemaVersion = 1;
    ProjectMetadata metadata{};
    std::vector<IfcLevel> levels;
    std::vector<IfcGridLine> grids;
    std::vector<IfcFamilyType> familyTypes;
    std::vector<BimWorkset> worksets;
    std::string activeDesignOption = "Main Model";
    std::vector<SavedCameraView> savedCameras;
};

/// Pure headless C++20 `.sparkbim.json` sidecar serializer (zero Qt).
/// Persists Revit-style project metadata, revisions, levels, grids, family types,
/// worksets, active design option, and saved camera views alongside an IFC4 file.
class ProjectSidecarIO {
public:
    [[nodiscard]] static ProjectSidecar Capture(
        const IfcDocument& doc,
        const BimWorksetManager& worksets,
        const ProjectMetadata& meta = {},
        const std::vector<SavedCameraView>& cameras = {});

    [[nodiscard]] static std::string SerializeJson(const ProjectSidecar& sidecar);

    [[nodiscard]] static Result<ProjectSidecar> ParseJson(const std::string& jsonText);

    [[nodiscard]] static Result<bool> SaveToFile(
        const ProjectSidecar& sidecar,
        const std::filesystem::path& path);

    [[nodiscard]] static Result<ProjectSidecar> LoadFromFile(
        const std::filesystem::path& path);

    static void ApplyTo(
        const ProjectSidecar& sidecar,
        IfcDocument& doc,
        BimWorksetManager& worksets);
};

} // namespace spark3d::bim
