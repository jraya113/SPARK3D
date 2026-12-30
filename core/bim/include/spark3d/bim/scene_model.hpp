#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <array>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

struct ColorRgba {
    float r = 0.75f;
    float g = 0.75f;
    float b = 0.75f;
    float a = 1.0f;
};

struct RenderVertex {
    Vec3 position{};
    Vec3 normal{};
};

struct RenderMeshNode {
    std::string globalId;
    std::string name;
    IfcElementType type = IfcElementType::Generic;
    IfcDiscipline discipline = IfcDiscipline::Architecture;
    std::string levelGlobalId;
    ColorRgba color{};
    Aabb3 clippedBounds{};
    bool hasClash = false;
    std::vector<RenderVertex> vertices;
    std::vector<std::uint32_t> indices; // triangles (3 indices per face)
};

struct RenderScene {
    std::vector<RenderMeshNode> nodes;
    Aabb3 bounds{};
    std::size_t totalVertices = 0;
    std::size_t totalTriangles = 0;
    std::size_t clashHighlightedCount = 0;
};

/// The picture of one part. `openings` are the bounds of the doors and windows in it, and `section` cuts it off.
[[nodiscard]] RenderMeshNode NodeOf(const IfcElement& element, const std::vector<Aabb3>& openings, bool hasClash, const Aabb3* section = nullptr);

struct ElementInspection {
    bool found = false;
    std::string globalId;
    std::string name;
    std::string ifcEntity;
    std::string discipline;
    std::string levelName;
    double levelElevationMeters = 0.0;
    std::string materialName;
    std::string familyTypeId;
    std::string familyName;
    std::string typeName;
    std::string phase = "New Construction";
    std::string hostGlobalId;
    double volumeM3 = 0.0;
    double footprintM2 = 0.0;
    Aabb3 bounds{};
    std::map<std::string, std::string> properties;
    std::vector<std::string> clashIds;
};

/// First-person eye-height walkthrough camera (Revit-style WASD + mouse look).
class WalkthroughCamera {
public:
    static constexpr double kDefaultEyeHeightMeters = 1.65;

    WalkthroughCamera() = default;

    void JumpToLevel(double levelElevationMeters, double x = 2.0, double y = 2.0);
    void MoveForward(double distanceMeters);
    void StrafeRight(double distanceMeters);
    void Elevate(double deltaZ);
    void Turn(double deltaYawDeg, double deltaPitchDeg);

    [[nodiscard]] Vec3 Position() const noexcept { return position_; }
    [[nodiscard]] Vec3 Forward() const noexcept;
    [[nodiscard]] Vec3 Target(double distance = 5.0) const noexcept;
    [[nodiscard]] Vec3 Up() const noexcept { return {0.0, 0.0, 1.0}; }
    [[nodiscard]] double YawDeg() const noexcept { return yawDeg_; }
    [[nodiscard]] double PitchDeg() const noexcept { return pitchDeg_; }

private:
    Vec3 position_{2.0, 2.0, kDefaultEyeHeightMeters};
    double yawDeg_ = 45.0;   // 0 = +X, 90 = +Y
    double pitchDeg_ = 0.0;  // clamped to [-80, +80]
};

/// Headless Stage A BIM Viewer & Inspector controller (zero Qt).
/// Consumed identically by Desktop (Qt 6 + VTK), Tablet (QML + GLES), and CLI.
class BimViewerSession {
public:
    explicit BimViewerSession(IfcDocument document = BuildDemoOfficeBuilding());

    [[nodiscard]] static IfcDocument BuildDemoOfficeBuilding();
    [[nodiscard]] static IfcDocument BuildGableHouseTemplate();
    [[nodiscard]] static IfcDocument BuildTowerTemplate(int storyCount = 5);

    [[nodiscard]] IfcDocument& Document() noexcept { return document_; }
    [[nodiscard]] const IfcDocument& Document() const noexcept { return document_; }

    // --- Snapshot-based Undo / Redo & Delete ---
    void PushUndoSnapshot();
    bool DeleteElement(std::string_view globalId);
    [[nodiscard]] bool CanUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool CanRedo() const noexcept { return !redoStack_.empty(); }
    bool Undo();
    bool Redo();

    // --- Visibility filters ---
    void SetLevelVisible(const std::string& levelGlobalId, bool visible);
    [[nodiscard]] bool IsLevelVisible(std::string_view levelGlobalId) const;
    void SetDisciplineVisible(IfcDiscipline discipline, bool visible);
    [[nodiscard]] bool IsDisciplineVisible(IfcDiscipline discipline) const;
    void SetCategoryVisible(IfcElementType type, bool visible);
    [[nodiscard]] bool IsCategoryVisible(IfcElementType type) const;
    void SetWorksetVisible(const std::string& worksetId, bool visible);
    [[nodiscard]] bool IsWorksetVisible(std::string_view worksetId) const;
    void SetPhaseFilter(PhaseFilter filter) noexcept { phaseFilter_ = filter; }
    [[nodiscard]] PhaseFilter ActivePhaseFilter() const noexcept { return phaseFilter_; }
    void SetHighlightClashes(bool enabled) noexcept { highlightClashes_ = enabled; }
    [[nodiscard]] bool HighlightClashes() const noexcept { return highlightClashes_; }

    // --- Interactive 6-face Section Box ---
    void SetSectionBox(const SectionBox3D& box) noexcept { sectionBox_ = box; }
    [[nodiscard]] const SectionBox3D& SectionBox() const noexcept { return sectionBox_; }
    void ResetSectionBoxToProjectBounds();

    // --- Camera ---
    [[nodiscard]] WalkthroughCamera& Camera() noexcept { return camera_; }
    [[nodiscard]] const WalkthroughCamera& Camera() const noexcept { return camera_; }

    // --- Scene generation & inspection ---
    [[nodiscard]] RenderScene BuildRenderScene() const;
    [[nodiscard]] ElementInspection InspectElement(std::string_view globalId) const;

    // --- Export triangulated scene to Wavefront OBJ ---
    [[nodiscard]] static Result<bool> ExportSceneObj(
        const RenderScene& scene,
        const std::filesystem::path& outputPath);

    /// The color from another program, or else that of its kind
    [[nodiscard]] static ColorRgba ColorOf(const IfcElement& element) noexcept;
    [[nodiscard]] static ColorRgba DefaultColorFor(
        IfcDiscipline discipline,
        IfcElementType type,
        bool isClashing) noexcept;

private:
    IfcDocument document_;
    std::vector<IfcDocument> undoStack_;
    std::vector<IfcDocument> redoStack_;
    std::set<std::string> hiddenLevels_;
    std::set<IfcDiscipline> hiddenDisciplines_;
    std::set<IfcElementType> hiddenCategories_;
    std::set<std::string> hiddenWorksets_;
    PhaseFilter phaseFilter_ = PhaseFilter::ShowAll;
    bool highlightClashes_ = true;
    SectionBox3D sectionBox_{};
    WalkthroughCamera camera_{};
};

} // namespace spark3d::bim
