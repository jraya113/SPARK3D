#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spark3d::presentation {

struct CameraPose {
    std::array<double, 3> position{180.0, -180.0, 140.0};
    std::array<double, 3> focalPoint{0.0, 0.0, 0.0};
    std::array<double, 3> viewUp{0.0, 0.0, 1.0};
};

struct PartTransformKey {
    double timeSec = 0.0;
    kernel::Vec3 translation{};
    kernel::Vec3 rotationDeg{};
};

struct StepPartState {
    std::string partId; // Stable OCCT body/part ID linked to the living CAD model
    bool visible = true;
    std::vector<PartTransformKey> transformPath; // Exploded-view / insertion trajectory
    kernel::Vec3 explosionDirection{0.0, 0.0, 1.0};
    double explosionDistance = 0.0;
};

struct StepCallout {
    std::string id;
    std::string partId;
    kernel::Vec3 anchor{};
    kernel::Vec3 arrowTip{};
    std::string label;
};

struct TorqueSpec {
    std::string fastenerId;
    double valueNm = 0.0;
    double tolerancePct = 5.0;
    std::string note;
};

struct ToolSpec {
    std::string id;
    std::string name;
    std::string sizeOrRating;
    bool isFixture = false;
};

struct ConsumableSpec {
    std::string id;
    std::string name;       // e.g. "Loctite 243", "Molykote Grease"
    std::string quantity;   // e.g. "2 drops", "0.5 g"
};

struct BuildStep {
    std::string id;
    int orderIndex = 0;
    std::string title;
    std::string instructionText;
    double durationSec = 3.0;
    CameraPose camera{};
    std::vector<StepPartState> partStates;
    std::vector<StepCallout> callouts;
    std::vector<TorqueSpec> torqueSpecs;
    std::vector<ToolSpec> tools;
    std::vector<ConsumableSpec> consumables;
};

struct PresentationPartInfo {
    std::string partId;
    std::string partName;
    std::string partNumber;
    std::string material;
    int quantity = 1;
};

struct PresentationDocument {
    std::string id = "pres_1";
    std::string title = "Spark Designer Assembly Work Instructions";
    std::string revision = "A";
    std::vector<PresentationPartInfo> partCatalog;
    std::vector<BuildStep> steps;
};

struct CollisionResult {
    bool hasCollision = false;
    double minClearance = 0.0;
    double sampleDistance = 0.0;
    std::string movingPartId;
    std::string obstaclePartId;
    kernel::Vec3 nearestPointOnMoving{};
    kernel::Vec3 nearestPointOnObstacle{};
    std::string message;
    bool isContact = false; // the parts touch without overlapping
};

struct MbomRow {
    int itemNo = 0;
    std::string partId;
    std::string partNumber;
    std::string name;
    std::string material;
    int quantity = 1;
    std::string firstStepId;
};

struct BopRow {
    int stepNumber = 0;
    std::string stepId;
    std::string title;
    std::string instruction;
    double durationSec = 0.0;
    std::string toolsAndFixtures;
    std::string torqueSpecs;
    std::string consumables;
};

struct VideoExportOptions {
    int width = 1280;
    int height = 720;
    int fps = 30;
    std::string format = "mp4"; // "mp4" or "webm"
    std::filesystem::path ffmpegExe;
};

} // namespace spark3d::presentation
