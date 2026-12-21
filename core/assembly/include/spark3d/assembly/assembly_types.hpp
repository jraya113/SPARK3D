#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <string>
#include <vector>

namespace spark3d::assembly {

/// 3D rigid transform (translation + Euler XYZ degrees).
struct Transform3D {
    kernel::Vec3 translation{};
    kernel::Vec3 rotationDeg{}; // rx, ry, rz in degrees

    [[nodiscard]] bool IsIdentity() const noexcept {
        return translation.x == 0.0 && translation.y == 0.0 && translation.z == 0.0 &&
               rotationDeg.x == 0.0 && rotationDeg.y == 0.0 && rotationDeg.z == 0.0;
    }
};

struct PrototypePart {
    std::string partNumber;
    std::string name;
    std::string material = "Steel";
    double densityKgM3 = 7850.0;
    kernel::Shape shape;
    double volumeMm3 = 0.0;
};

struct ComponentInstance {
    std::string instanceId;
    std::string partNumber;
    std::string groupName;
    Transform3D transform{};
    bool grounded = false;
};

struct BomRow {
    std::string partNumber;
    std::string name;
    std::string material;
    int quantity = 0;
    double unitMassKg = 0.0;
    double totalMassKg = 0.0;
};

enum class JointType {
    Rigid,       // 0 DOF
    Rotational,  // 1 DOF (revolute around axis)
    Slider,      // 1 DOF (prismatic along axis)
    Cylindrical, // 2 DOF (rotate + slide along axis)
};

enum class MateType {
    Mate,
    Flush,
    Angle,
    Tangent,
};

struct AssemblyConstraint {
    std::string id;
    bool isJoint = true;
    JointType jointType = JointType::Rigid;
    MateType mateType = MateType::Mate;
    std::string instanceA;
    std::string instanceB;
    kernel::Axis3 axisA{};
    kernel::Axis3 axisB{};
    double value = 0.0; // offset mm or angle deg
};

struct SolveAssemblyResult {
    bool ok = false;
    int totalRemainingDof = 0;
    int constrainedPairs = 0;
    std::string message;
};

struct InterferenceReport {
    std::string instanceA;
    std::string instanceB;
    bool hasCollision = false;
    double minDistanceMm = 0.0;
    double requiredClearanceMm = 0.0;
};

enum class FastenerStandard {
    ISO,
    ANSI,
};

enum class FastenerType {
    HexBolt,
    SocketHeadCapScrew,
    HexNut,
    FlatWasher,
};

struct FastenerSpec {
    FastenerStandard standard = FastenerStandard::ISO;
    FastenerType type = FastenerType::HexBolt;
    double nominalDiameterMm = 8.0; // e.g. M8
    double lengthMm = 25.0;         // shank length for bolts/screws
};

} // namespace spark3d::assembly
