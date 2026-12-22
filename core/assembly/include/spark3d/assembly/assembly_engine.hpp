#pragma once

#include "spark3d/assembly/assembly_types.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::assembly {

/// Lightweight XCAF-backed multi-body assembly engine supporting:
/// - Shared prototype B-Rep instancing with independent gp_Trsf transforms
/// - Structured BOM extraction (part number, quantity, material, mass)
/// - 3D Joints (Rigid, Rotational, Slider, Cylindrical) & Mates (Mate, Flush, Angle, Tangent)
///   with remaining DOF reporting
/// - One-step Shapr3D-style Align (face-to-face / axis-to-axis)
/// - Static & dynamic interference/clearance checks via OCCT BRepExtrema_DistShapeShape
/// - Parametric Standard Fasteners generator (ISO/ANSI)
/// Zero Qt dependencies.
class AssemblyEngine {
public:
    AssemblyEngine();
    ~AssemblyEngine();

    AssemblyEngine(const AssemblyEngine&) = delete;
    AssemblyEngine& operator=(const AssemblyEngine&) = delete;
    AssemblyEngine(AssemblyEngine&&) noexcept;
    AssemblyEngine& operator=(AssemblyEngine&&) noexcept;

    // --- XCAF Prototype & Instance Management ---
    kernel::Result<bool> RegisterPrototype(
        const std::string& partNumber,
        const std::string& name,
        const kernel::Shape& shape,
        const std::string& material = "Steel",
        double densityKgM3 = 7850.0);

    kernel::Result<bool> PlaceInstance(
        const std::string& instanceId,
        const std::string& partNumber,
        const Transform3D& transform = {},
        bool grounded = false,
        const std::string& groupName = {});

    kernel::Result<bool> SetInstanceTransform(
        std::string_view instanceId,
        const Transform3D& transform);

    [[nodiscard]] std::optional<Transform3D> GetInstanceTransform(
        std::string_view instanceId) const;

    [[nodiscard]] kernel::Result<kernel::Shape> GetTransformedInstanceShape(
        std::string_view instanceId) const;

    [[nodiscard]] std::vector<ComponentInstance> ListInstances() const;
    [[nodiscard]] std::vector<PrototypePart> ListPrototypes() const;
    [[nodiscard]] std::size_t PrototypeCount() const noexcept;
    [[nodiscard]] std::size_t InstanceCount() const noexcept;
    /// Returns true if every instance referencing `partNumber` shares the exact same XCAF prototype TDF_Label.
    [[nodiscard]] bool VerifySharedXcafPrototype(std::string_view partNumber) const;

    // --- Structured BOM Extraction ---
    [[nodiscard]] std::vector<BomRow> ExtractBom() const;

    // --- Joints, Mates & DOF Solver ---
    void AddJoint(
        const std::string& id,
        JointType type,
        const std::string& instanceA,
        const std::string& instanceB,
        const kernel::Axis3& axisA = {},
        const kernel::Axis3& axisB = {});

    void AddMate(
        const std::string& id,
        MateType type,
        const std::string& instanceA,
        const std::string& instanceB,
        const kernel::Axis3& axisA = {},
        const kernel::Axis3& axisB = {},
        double value = 0.0);

    /// Moves and rotates parts until every joint and mate holds. Axes are in each part's own
    /// coordinates, and motion that a constraint leaves free is kept as it is. If a constraint
    /// is unsupported or cannot be met, `ok` is false and no part moves.
    [[nodiscard]] SolveAssemblyResult SolveConstraints();
    [[nodiscard]] int ComputeRemainingDof() const;

    // --- Shapr3D-style One-Step Align ---
    /// Rotates and moves a part so that `movingPoint` lands on `targetPoint`. All points and
    /// directions are in world coordinates. The normals end up opposed if `flip`, else equal.
    kernel::Result<bool> AlignFaceToFace(
        std::string_view movingInstanceId,
        const kernel::Vec3& movingPoint,
        const kernel::Vec3& movingNormal,
        const kernel::Vec3& targetPoint,
        const kernel::Vec3& targetNormal,
        bool flip = true);

    kernel::Result<bool> AlignAxisToAxis(
        std::string_view movingInstanceId,
        const kernel::Axis3& movingAxis,
        const kernel::Axis3& targetAxis);

    // --- Static & Dynamic Interference / Clearance (BRepExtrema_DistShapeShape) ---
    // Parts that only touch are not a collision, unless a clearance is required.
    [[nodiscard]] kernel::Result<InterferenceReport> CheckClearance(
        std::string_view instanceA,
        std::string_view instanceB,
        double requiredClearanceMm = 0.0) const;

    [[nodiscard]] std::vector<InterferenceReport> CheckAllInterferences(
        double requiredClearanceMm = 0.0) const;

    [[nodiscard]] std::vector<InterferenceReport> CheckDynamicSweep(
        std::string_view movingInstanceId,
        const kernel::Vec3& sweepTranslation,
        int steps = 10,
        double requiredClearanceMm = 0.0) const;

    // --- Standard Fasteners Generator (ISO / ANSI) ---
    [[nodiscard]] static kernel::Result<kernel::Shape> GenerateFastener(
        const FastenerSpec& spec);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::assembly
