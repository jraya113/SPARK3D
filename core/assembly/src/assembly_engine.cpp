#include "spark3d/assembly/assembly_engine.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Standard_Failure.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace spark3d::assembly {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;

TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

kernel::Shape FromOcct(const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return {};
    }
    std::ostringstream oss;
    BRepTools::Write(shape, oss);
    auto res = kernel::KernelAdapter::DeserializeBrep(oss.str());
    return res ? res.value : kernel::Shape{};
}

gp_Trsf ToGpTrsf(const Transform3D& tf) {
    gp_Trsf rx;
    rx.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), tf.rotationDeg.x * kDegToRad);
    gp_Trsf ry;
    ry.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), tf.rotationDeg.y * kDegToRad);
    gp_Trsf rz;
    rz.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), tf.rotationDeg.z * kDegToRad);
    gp_Trsf tr;
    tr.SetTranslation(gp_Vec(tf.translation.x, tf.translation.y, tf.translation.z));
    return tr * rz * ry * rx;
}

int JointDofCost(JointType type) {
    switch (type) {
    case JointType::Rigid:       return 6;
    case JointType::Rotational:  return 5;
    case JointType::Slider:      return 5;
    case JointType::Cylindrical: return 4;
    }
    return 6;
}

int MateDofCost(MateType type) {
    switch (type) {
    case MateType::Mate:    return 3;
    case MateType::Flush:   return 3;
    case MateType::Angle:   return 1;
    case MateType::Tangent: return 1;
    }
    return 1;
}

Transform3D FromGpTrsf(const gp_Trsf& trsf) {
    // Inverse of ToGpTrsf: the rotation is Rz * Ry * Rx.
    const gp_Mat m = trsf.VectorialPart();
    const gp_XYZ& t = trsf.TranslationPart();
    double rx = 0.0;
    double rz = 0.0;
    const double ry = std::asin(std::clamp(-m.Value(3, 1), -1.0, 1.0));
    if (std::abs(m.Value(3, 1)) < 1.0 - 1.0e-12) {
        rx = std::atan2(m.Value(3, 2), m.Value(3, 3));
        rz = std::atan2(m.Value(2, 1), m.Value(1, 1));
    } else {
        rz = std::atan2(-m.Value(1, 2), m.Value(2, 2)); // rx and rz share an axis here
    }
    return {{t.X(), t.Y(), t.Z()}, {rx / kDegToRad, ry / kDegToRad, rz / kDegToRad}};
}

constexpr double kLinearTol = 1.0e-5;  // mm
constexpr double kAngularTol = 1.0e-7; // rad

gp_Dir AnyPerpendicular(const gp_Dir& d) {
    return gp_Ax2(gp_Pnt(), d).XDirection();
}

/// Rotation about `pivot` that turns `from` towards `to`, stopping `gap` radians short.
gp_Trsf RotateTowards(const gp_Pnt& pivot, const gp_Dir& from, const gp_Dir& to, double gap = 0.0) {
    const double angle = from.Angle(to);
    gp_Trsf rotation;
    if (std::abs(angle - gap) <= kAngularTol * 0.1) {
        return rotation;
    }
    const bool parallel = angle < 1.0e-9 || angle > kPi - 1.0e-9;
    const gp_Dir axis = parallel ? AnyPerpendicular(from) : from.Crossed(to);
    rotation.SetRotation(gp_Ax1(pivot, axis), angle - gap);
    return rotation;
}

gp_Trsf Translation(const gp_Vec& v) {
    gp_Trsf t;
    t.SetTranslation(v);
    return t;
}

/// How far a constraint is from being met.
struct Mismatch {
    double linear = 0.0;
    double angular = 0.0;

    [[nodiscard]] bool Ok() const { return linear <= kLinearTol && angular <= kAngularTol * 10.0; }
};

/// One constraint, seen from the part that will move.
struct SolverConstraint {
    const AssemblyConstraint* source = nullptr;
    std::string moving;
    std::string fixed;
    kernel::Axis3 movingAxis{};
    kernel::Axis3 fixedAxis{};
    bool canMove = true;
    bool locked = false;     // `relative` holds the pose to keep
    gp_Trsf relative;        // moving part relative to the fixed one, for Rigid and Slider

    [[nodiscard]] bool KeepsRotation() const {
        return source->isJoint && (source->jointType == JointType::Rigid ||
                                   source->jointType == JointType::Slider);
    }
    [[nodiscard]] bool SlidesAlongAxis() const {
        return source->isJoint && (source->jointType == JointType::Slider ||
                                   source->jointType == JointType::Cylindrical);
    }
};

using Poses = std::map<std::string, gp_Trsf>;

gp_Ax1 ToWorld(const kernel::Axis3& axis, const gp_Trsf& pose) {
    const gp_Ax1 local(gp_Pnt(axis.origin.x, axis.origin.y, axis.origin.z),
                       gp_Dir(axis.direction.x, axis.direction.y, axis.direction.z));
    return local.Transformed(pose);
}

/// Translation still needed to bring the moving axis into place.
gp_Vec MissingTranslation(const SolverConstraint& c, const gp_Ax1& moving, const gp_Ax1& fixed) {
    const gp_Vec gap(moving.Location(), fixed.Location());
    const gp_Vec along(fixed.Direction());
    if (!c.source->isJoint) {
        if (c.source->mateType == MateType::Angle) {
            return gp_Vec();
        }
        return along * (gap.Dot(along) + c.source->value); // planes only fix the normal distance
    }
    return c.SlidesAlongAxis() ? gap - along * gap.Dot(along) : gap;
}

gp_Dir TargetDirection(const SolverConstraint& c, const gp_Ax1& fixed) {
    const bool opposed = !c.source->isJoint && c.source->mateType == MateType::Mate;
    return opposed ? fixed.Direction().Reversed() : fixed.Direction();
}

double TargetAngle(const SolverConstraint& c) {
    const bool isAngle = !c.source->isJoint && c.source->mateType == MateType::Angle;
    return isAngle ? std::abs(c.source->value) * kDegToRad : 0.0;
}

Mismatch Measure(const SolverConstraint& c, const Poses& poses) {
    const gp_Trsf& movingPose = poses.at(c.moving);
    const gp_Trsf& fixedPose = poses.at(c.fixed);
    const gp_Ax1 moving = ToWorld(c.movingAxis, movingPose);
    const gp_Ax1 fixed = ToWorld(c.fixedAxis, fixedPose);
    Mismatch m;
    m.linear = MissingTranslation(c, moving, fixed).Magnitude();
    m.angular = std::abs(moving.Direction().Angle(TargetDirection(c, fixed)) - TargetAngle(c));
    if (c.locked) {
        const gp_Trsf drift = (fixedPose * c.relative).Inverted() * movingPose;
        gp_Vec axis;
        double angle = 0.0;
        drift.GetRotation().GetVectorAndAngle(axis, angle);
        m.angular = std::max(m.angular, std::min(std::abs(angle), 2.0 * kPi - std::abs(angle)));
    }
    return m;
}

void Apply(SolverConstraint& c, Poses& poses) {
    gp_Trsf& pose = poses.at(c.moving);
    const gp_Trsf& fixedPose = poses.at(c.fixed);
    if (c.locked) {
        // Restore the rotation that the joint keeps, leaving the part where it is.
        gp_Trsf target = fixedPose * c.relative;
        target.SetTranslationPart(gp_Vec(pose.TranslationPart()));
        pose = target;
    }
    const gp_Ax1 fixed = ToWorld(c.fixedAxis, fixedPose);
    gp_Ax1 moving = ToWorld(c.movingAxis, pose);
    pose = RotateTowards(moving.Location(), moving.Direction(), TargetDirection(c, fixed),
                         TargetAngle(c)) * pose;
    moving = ToWorld(c.movingAxis, pose);
    pose = Translation(MissingTranslation(c, moving, fixed)) * pose;
    if (c.KeepsRotation() && !c.locked) {
        c.relative = fixedPose.Inverted() * pose;
        c.locked = true;
    }
}

} // namespace

struct AssemblyEngine::Impl {
    opencascade::handle<XCAFApp_Application> app;
    opencascade::handle<TDocStd_Document> xcafDoc;
    opencascade::handle<XCAFDoc_ShapeTool> shapeTool;
    TDF_Label rootAsmLabel;

    std::map<std::string, PrototypePart> prototypes;
    std::map<std::string, TDF_Label> prototypeLabels;
    std::map<std::string, TopoDS_Shape> prototypeShapes;

    std::map<std::string, ComponentInstance> instances;
    std::map<std::string, TDF_Label> instanceLabels;

    std::vector<AssemblyConstraint> constraints;

    Impl() {
        app = XCAFApp_Application::GetApplication();
        app->NewDocument("MDTV-XCAF", xcafDoc);
        shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());
        rootAsmLabel = shapeTool->NewShape();
        TDataStd_Name::Set(rootAsmLabel, TCollection_ExtendedString("SPARK3D_Assembly"));
    }

    // The application keeps the document alive until it is closed.
    ~Impl() {
        shapeTool.Nullify();
        try {
            app->Close(xcafDoc);
        } catch (const Standard_Failure&) {
            // Nothing useful can be done here, and a destructor must not throw.
        }
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    /// Number of constraints between each part and the nearest grounded part.
    std::map<std::string, int> DistanceFromGround() const {
        std::map<std::string, int> distance;
        std::vector<std::string> queue;
        for (const auto& [id, inst] : instances) {
            if (inst.grounded) {
                distance[id] = 0;
                queue.push_back(id);
            }
        }
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const std::string current = queue[i];
            for (const auto& c : constraints) {
                for (const auto& [from, to] : {std::pair{c.instanceA, c.instanceB},
                                               std::pair{c.instanceB, c.instanceA}}) {
                    if (from == current && instances.contains(to) && !distance.contains(to)) {
                        distance[to] = distance[current] + 1;
                        queue.push_back(to);
                    }
                }
            }
        }
        return distance;
    }

    TopoDS_Shape MaterializeInstance(const ComponentInstance& inst) const {
        const auto it = prototypeShapes.find(inst.partNumber);
        if (it == prototypeShapes.end() || it->second.IsNull()) {
            return TopoDS_Shape();
        }
        const gp_Trsf trsf = ToGpTrsf(inst.transform);
        return it->second.Moved(TopLoc_Location(trsf));
    }
};

AssemblyEngine::AssemblyEngine()
    : impl_(std::make_unique<Impl>()) {}

AssemblyEngine::~AssemblyEngine() = default;
AssemblyEngine::AssemblyEngine(AssemblyEngine&&) noexcept = default;
AssemblyEngine& AssemblyEngine::operator=(AssemblyEngine&&) noexcept = default;

kernel::Result<bool> AssemblyEngine::RegisterPrototype(
    const std::string& partNumber,
    const std::string& name,
    const kernel::Shape& shape,
    const std::string& material,
    double densityKgM3) {
    if (partNumber.empty() || shape.IsNull()) {
        return kernel::Result<bool>::Failure("RegisterPrototype: invalid part number or null shape");
    }
    const TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<bool>::Failure("RegisterPrototype: failed to materialize OCCT shape");
    }
    const auto volRes = kernel::KernelAdapter::ComputeVolume(shape);
    const TDF_Label protoLabel = impl_->shapeTool->AddShape(occt, false);
    TDataStd_Name::Set(protoLabel, TCollection_ExtendedString(name.empty() ? partNumber.c_str() : name.c_str()));

    PrototypePart part;
    part.partNumber = partNumber;
    part.name = name.empty() ? partNumber : name;
    part.material = material;
    part.densityKgM3 = densityKgM3;
    part.shape = shape;
    part.volumeMm3 = volRes ? volRes.value : 0.0;

    impl_->prototypes[partNumber] = std::move(part);
    impl_->prototypeLabels[partNumber] = protoLabel;
    impl_->prototypeShapes[partNumber] = occt;
    return kernel::Result<bool>::Success(true);
}

kernel::Result<bool> AssemblyEngine::PlaceInstance(
    const std::string& instanceId,
    const std::string& partNumber,
    const Transform3D& transform,
    bool grounded,
    const std::string& groupName) {
    if (instanceId.empty()) {
        return kernel::Result<bool>::Failure("PlaceInstance: instance ID must not be empty");
    }
    const auto pIt = impl_->prototypeLabels.find(partNumber);
    if (pIt == impl_->prototypeLabels.end()) {
        return kernel::Result<bool>::Failure(
            "PlaceInstance: unknown prototype part number '" + partNumber + "'");
    }
    const TopLoc_Location loc(ToGpTrsf(transform));
    const TDF_Label compLabel =
        impl_->shapeTool->AddComponent(impl_->rootAsmLabel, pIt->second, loc);
    TDataStd_Name::Set(compLabel, TCollection_ExtendedString(instanceId.c_str()));

    impl_->instances[instanceId] = {instanceId, partNumber, groupName, transform, grounded};
    impl_->instanceLabels[instanceId] = compLabel;
    return kernel::Result<bool>::Success(true);
}

kernel::Result<bool> AssemblyEngine::SetInstanceTransform(
    std::string_view instanceId,
    const Transform3D& transform) {
    const auto it = impl_->instances.find(std::string(instanceId));
    if (it == impl_->instances.end()) {
        return kernel::Result<bool>::Failure("SetInstanceTransform: unknown instance ID");
    }
    it->second.transform = transform;
    const auto lIt = impl_->instanceLabels.find(std::string(instanceId));
    if (lIt != impl_->instanceLabels.end()) {
        // Update XCAF component location by replacing the component reference
        const auto pIt = impl_->prototypeLabels.find(it->second.partNumber);
        if (pIt != impl_->prototypeLabels.end()) {
            impl_->shapeTool->RemoveComponent(lIt->second);
            const TDF_Label updated =
                impl_->shapeTool->AddComponent(impl_->rootAsmLabel, pIt->second, TopLoc_Location(ToGpTrsf(transform)));
            TDataStd_Name::Set(updated, TCollection_ExtendedString(std::string(instanceId).c_str()));
            lIt->second = updated;
        }
    }
    return kernel::Result<bool>::Success(true);
}

std::optional<Transform3D> AssemblyEngine::GetInstanceTransform(std::string_view instanceId) const {
    const auto it = impl_->instances.find(std::string(instanceId));
    if (it == impl_->instances.end()) {
        return std::nullopt;
    }
    return it->second.transform;
}

kernel::Result<kernel::Shape> AssemblyEngine::GetTransformedInstanceShape(
    std::string_view instanceId) const {
    const auto it = impl_->instances.find(std::string(instanceId));
    if (it == impl_->instances.end()) {
        return kernel::Result<kernel::Shape>::Failure("GetTransformedInstanceShape: unknown instance ID");
    }
    const TopoDS_Shape moved = impl_->MaterializeInstance(it->second);
    if (moved.IsNull()) {
        return kernel::Result<kernel::Shape>::Failure("GetTransformedInstanceShape: null shape");
    }
    return kernel::Result<kernel::Shape>::Success(FromOcct(moved));
}

std::vector<ComponentInstance> AssemblyEngine::ListInstances() const {
    std::vector<ComponentInstance> out;
    out.reserve(impl_->instances.size());
    for (const auto& [id, inst] : impl_->instances) {
        out.push_back(inst);
    }
    return out;
}

std::vector<PrototypePart> AssemblyEngine::ListPrototypes() const {
    std::vector<PrototypePart> out;
    out.reserve(impl_->prototypes.size());
    for (const auto& [pn, proto] : impl_->prototypes) {
        out.push_back(proto);
    }
    return out;
}

std::size_t AssemblyEngine::PrototypeCount() const noexcept {
    return impl_->prototypes.size();
}

std::size_t AssemblyEngine::InstanceCount() const noexcept {
    return impl_->instances.size();
}

bool AssemblyEngine::VerifySharedXcafPrototype(std::string_view partNumber) const {
    const auto pIt = impl_->prototypeLabels.find(std::string(partNumber));
    if (pIt == impl_->prototypeLabels.end()) {
        return false;
    }
    int verified = 0;
    for (const auto& [id, inst] : impl_->instances) {
        if (inst.partNumber != partNumber) {
            continue;
        }
        const auto lIt = impl_->instanceLabels.find(id);
        if (lIt == impl_->instanceLabels.end()) {
            return false;
        }
        TDF_Label referred;
        if (!impl_->shapeTool->GetReferredShape(lIt->second, referred) ||
            referred != pIt->second) {
            return false;
        }
        ++verified;
    }
    return verified > 0;
}

std::vector<BomRow> AssemblyEngine::ExtractBom() const {
    std::map<std::string, int> counts;
    for (const auto& [id, inst] : impl_->instances) {
        ++counts[inst.partNumber];
    }
    std::vector<BomRow> rows;
    rows.reserve(counts.size());
    for (const auto& [pn, qty] : counts) {
        const auto pIt = impl_->prototypes.find(pn);
        if (pIt == impl_->prototypes.end()) {
            continue;
        }
        const auto& proto = pIt->second;
        // Convert mm^3 -> m^3 (1e-9) * density (kg/m^3)
        const double unitMassKg = (proto.volumeMm3 * 1.0e-9) * proto.densityKgM3;
        rows.push_back({pn, proto.name, proto.material, qty, unitMassKg, unitMassKg * qty});
    }
    return rows;
}

void AssemblyEngine::AddJoint(
    const std::string& id,
    JointType type,
    const std::string& instanceA,
    const std::string& instanceB,
    const kernel::Axis3& axisA,
    const kernel::Axis3& axisB) {
    impl_->constraints.push_back({id, true, type, MateType::Mate, instanceA, instanceB, axisA, axisB, 0.0});
}

void AssemblyEngine::AddMate(
    const std::string& id,
    MateType type,
    const std::string& instanceA,
    const std::string& instanceB,
    const kernel::Axis3& axisA,
    const kernel::Axis3& axisB,
    double value) {
    impl_->constraints.push_back({id, false, JointType::Rigid, type, instanceA, instanceB, axisA, axisB, value});
}

int AssemblyEngine::ComputeRemainingDof() const {
    std::map<std::string, int> dof;
    for (const auto& [id, inst] : impl_->instances) {
        dof[id] = inst.grounded ? 0 : 6;
    }
    for (const auto& c : impl_->constraints) {
        const auto itA = dof.find(c.instanceA);
        const auto itB = dof.find(c.instanceB);
        if (itA == dof.end() || itB == dof.end()) {
            continue;
        }
        const int cost = c.isJoint ? JointDofCost(c.jointType) : MateDofCost(c.mateType);
        const auto instBIt = impl_->instances.find(c.instanceB);
        const bool bGrounded = (instBIt != impl_->instances.end() && instBIt->second.grounded);
        if (!bGrounded) {
            itB->second = std::max(0, itB->second - cost);
        } else {
            itA->second = std::max(0, itA->second - cost);
        }
    }
    int total = 0;
    for (const auto& [id, d] : dof) {
        total += d;
    }
    return total;
}

SolveAssemblyResult AssemblyEngine::SolveConstraints() {
    SolveAssemblyResult res;
    res.totalRemainingDof = ComputeRemainingDof();
    const auto fail = [&res](const std::string& reason) {
        res.ok = false;
        res.message = reason + ":";
        for (const auto& id : res.failedConstraints) {
            res.message += " '" + id + "'";
        }
        return res;
    };

    // 1. Refuse what cannot be solved before moving anything.
    const auto isZero = [](const kernel::Vec3& v) {
        return v.x * v.x + v.y * v.y + v.z * v.z <= 1.0e-18;
    };
    for (const auto& c : impl_->constraints) {
        if (!impl_->instances.contains(c.instanceA) || !impl_->instances.contains(c.instanceB) ||
            c.instanceA == c.instanceB || isZero(c.axisA.direction) || isZero(c.axisB.direction)) {
            res.failedConstraints.push_back(c.id);
        }
    }
    if (!res.failedConstraints.empty()) {
        return fail("Constraints need two different existing parts and valid axes");
    }
    for (const auto& c : impl_->constraints) {
        if (!c.isJoint && (c.mateType == MateType::Tangent ||
                           (c.mateType == MateType::Angle && std::abs(c.value) > 180.0))) {
            res.failedConstraints.push_back(c.id);
        }
    }
    if (!res.failedConstraints.empty()) {
        return fail("Not supported yet (tangent mates, and angles above 180 degrees)");
    }

    // 2. In each pair, the part further from the ground moves.
    const auto distance = impl_->DistanceFromGround();
    const auto distanceOf = [&distance](const std::string& id) {
        const auto it = distance.find(id);
        return it == distance.end() ? std::numeric_limits<int>::max() : it->second;
    };
    std::vector<SolverConstraint> solver;
    solver.reserve(impl_->constraints.size());
    for (const auto& c : impl_->constraints) {
        SolverConstraint sc;
        sc.source = &c;
        const bool moveA = distanceOf(c.instanceA) > distanceOf(c.instanceB);
        sc.moving = moveA ? c.instanceA : c.instanceB;
        sc.fixed = moveA ? c.instanceB : c.instanceA;
        sc.movingAxis = moveA ? c.axisA : c.axisB;
        sc.fixedAxis = moveA ? c.axisB : c.axisA;
        sc.canMove = !impl_->instances.at(sc.moving).grounded;
        solver.push_back(sc);
    }
    std::stable_sort(solver.begin(), solver.end(), [&](const auto& a, const auto& b) {
        return distanceOf(a.moving) < distanceOf(b.moving);
    });

    // 3. Meet the constraints one by one, and repeat while meeting one disturbs another.
    Poses poses;
    for (const auto& [id, inst] : impl_->instances) {
        poses[id] = ToGpTrsf(inst.transform);
    }
    constexpr int kMaxPasses = 200;
    bool solved = false;
    for (int pass = 0; pass < kMaxPasses && !solved; ++pass) {
        for (auto& c : solver) {
            if (c.canMove && (!Measure(c, poses).Ok() || (c.KeepsRotation() && !c.locked))) {
                Apply(c, poses);
            }
        }
        solved = std::all_of(solver.begin(), solver.end(), [&](const auto& c) {
            return Measure(c, poses).Ok();
        });
    }
    if (!solved) {
        for (const auto& c : solver) {
            if (!Measure(c, poses).Ok()) {
                res.failedConstraints.push_back(c.source->id);
            }
        }
        return fail("These constraints cannot be met together with the others");
    }

    for (const auto& c : solver) {
        if (c.canMove) {
            SetInstanceTransform(c.moving, FromGpTrsf(poses.at(c.moving)));
        }
    }
    res.ok = true;
    res.constrainedPairs = static_cast<int>(solver.size());
    res.message = "Solved " + std::to_string(res.constrainedPairs) +
                  " constraint(s); remaining DOF = " + std::to_string(res.totalRemainingDof);
    return res;
}

kernel::Result<bool> AssemblyEngine::AlignFaceToFace(
    std::string_view movingInstanceId,
    const kernel::Vec3& movingPoint,
    const kernel::Vec3& movingNormal,
    const kernel::Vec3& targetPoint,
    const kernel::Vec3& targetNormal,
    bool flip) {
    const auto tfOpt = GetInstanceTransform(movingInstanceId);
    if (!tfOpt) {
        return kernel::Result<bool>::Failure("AlignFaceToFace: unknown instance ID");
    }
    try {
        const gp_Pnt from(movingPoint.x, movingPoint.y, movingPoint.z);
        const gp_Pnt to(targetPoint.x, targetPoint.y, targetPoint.z);
        const gp_Dir fromDir(movingNormal.x, movingNormal.y, movingNormal.z);
        gp_Dir toDir(targetNormal.x, targetNormal.y, targetNormal.z);
        if (flip) {
            toDir.Reverse();
        }
        const gp_Trsf pose = Translation(gp_Vec(from, to)) * RotateTowards(from, fromDir, toDir) *
                             ToGpTrsf(*tfOpt);
        return SetInstanceTransform(movingInstanceId, FromGpTrsf(pose));
    } catch (const Standard_Failure&) {
        return kernel::Result<bool>::Failure("AlignFaceToFace: normals must not be zero");
    }
}

kernel::Result<bool> AssemblyEngine::AlignAxisToAxis(
    std::string_view movingInstanceId,
    const kernel::Axis3& movingAxis,
    const kernel::Axis3& targetAxis) {
    return AlignFaceToFace(
        movingInstanceId,
        movingAxis.origin,
        movingAxis.direction,
        targetAxis.origin,
        targetAxis.direction,
        false);
}

namespace {

kernel::Result<InterferenceReport> MeasureClearance(
    const TopoDS_Shape& a,
    const TopoDS_Shape& b,
    double requiredClearanceMm) {
    BRepExtrema_DistShapeShape dist(a, b);
    dist.Perform();
    if (!dist.IsDone()) {
        return kernel::Result<InterferenceReport>::Failure("BRepExtrema_DistShapeShape failed");
    }
    InterferenceReport r;
    r.minDistanceMm = dist.Value();
    r.requiredClearanceMm = requiredClearanceMm;
    bool overlaps = false;
    if (r.minDistanceMm <= kLinearTol) {
        const auto shared = kernel::KernelAdapter::SolidsOverlap(FromOcct(a), FromOcct(b));
        overlaps = !shared || shared.value; // if in doubt, warn
        r.isContact = !overlaps;
    }
    r.hasCollision = overlaps || (requiredClearanceMm > 0.0 &&
                                  r.minDistanceMm < requiredClearanceMm - kLinearTol);
    return kernel::Result<InterferenceReport>::Success(r);
}

} // namespace

kernel::Result<InterferenceReport> AssemblyEngine::CheckClearance(
    std::string_view instanceA,
    std::string_view instanceB,
    double requiredClearanceMm) const {
    const auto itA = impl_->instances.find(std::string(instanceA));
    const auto itB = impl_->instances.find(std::string(instanceB));
    if (itA == impl_->instances.end() || itB == impl_->instances.end()) {
        return kernel::Result<InterferenceReport>::Failure("CheckClearance: unknown instance ID");
    }
    const TopoDS_Shape sA = impl_->MaterializeInstance(itA->second);
    const TopoDS_Shape sB = impl_->MaterializeInstance(itB->second);
    if (sA.IsNull() || sB.IsNull()) {
        return kernel::Result<InterferenceReport>::Failure("CheckClearance: null shape");
    }
    try {
        auto r = MeasureClearance(sA, sB, requiredClearanceMm);
        if (!r) {
            r.error = "CheckClearance: " + r.error;
            return r;
        }
        r.value.instanceA = std::string(instanceA);
        r.value.instanceB = std::string(instanceB);
        return r;
    } catch (const Standard_Failure& ex) {
        return kernel::Result<InterferenceReport>::Failure(
            std::string("CheckClearance failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

std::vector<InterferenceReport> AssemblyEngine::CheckAllInterferences(
    double requiredClearanceMm) const {
    std::vector<InterferenceReport> hits;
    std::vector<std::string> ids;
    ids.reserve(impl_->instances.size());
    for (const auto& [id, inst] : impl_->instances) {
        ids.push_back(id);
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        for (std::size_t j = i + 1; j < ids.size(); ++j) {
            const auto r = CheckClearance(ids[i], ids[j], requiredClearanceMm);
            if (r && r.value.hasCollision) {
                hits.push_back(r.value);
            }
        }
    }
    return hits;
}

std::vector<InterferenceReport> AssemblyEngine::CheckDynamicSweep(
    std::string_view movingInstanceId,
    const kernel::Vec3& sweepTranslation,
    int steps,
    double requiredClearanceMm) const {
    std::vector<InterferenceReport> hits;
    const auto it = impl_->instances.find(std::string(movingInstanceId));
    if (it == impl_->instances.end() || steps < 1) {
        return hits;
    }
    const ComponentInstance baseInst = it->second;
    for (int s = 1; s <= steps; ++s) {
        const double t = static_cast<double>(s) / static_cast<double>(steps);
        ComponentInstance moved = baseInst;
        moved.transform.translation.x += sweepTranslation.x * t;
        moved.transform.translation.y += sweepTranslation.y * t;
        moved.transform.translation.z += sweepTranslation.z * t;
        const TopoDS_Shape sMoving = impl_->MaterializeInstance(moved);
        if (sMoving.IsNull()) continue;

        for (const auto& [otherId, otherInst] : impl_->instances) {
            if (otherId == movingInstanceId) continue;
            const TopoDS_Shape sOther = impl_->MaterializeInstance(otherInst);
            if (sOther.IsNull()) continue;
            auto r = MeasureClearance(sMoving, sOther, requiredClearanceMm);
            if (r && r.value.hasCollision) {
                r.value.instanceA = std::string(movingInstanceId);
                r.value.instanceB = otherId;
                hits.push_back(r.value);
                break;
            }
        }
    }
    return hits;
}

kernel::Result<kernel::Shape> AssemblyEngine::GenerateFastener(const FastenerSpec& spec) {
    const double d = std::max(1.0, spec.nominalDiameterMm);
    const double len = std::max(2.0, spec.lengthMm);
    const bool isIso = (spec.standard == FastenerStandard::ISO);
    const double headHeight = isIso ? (0.65 * d) : (0.70 * d);
    const double acrossFlats = isIso ? (1.55 * d) : (1.50 * d);

    auto makeHexFace = [](double af, double z) {
        const double r = af / std::sqrt(3.0);
        std::vector<kernel::Vec2> pts;
        pts.reserve(6);
        for (int i = 0; i < 6; ++i) {
            const double ang = static_cast<double>(i) * (kPi / 3.0);
            pts.push_back({r * std::cos(ang), r * std::sin(ang)});
        }
        kernel::Plane3 pl;
        pl.origin = {0.0, 0.0, z};
        return kernel::KernelAdapter::MakePolygonFace(pts, pl);
    };

    switch (spec.type) {
    case FastenerType::HexBolt: {
        const auto hexFace = makeHexFace(acrossFlats, 0.0);
        if (!hexFace) return hexFace;
        const auto head = kernel::KernelAdapter::Extrude(hexFace.value, {0.0, 0.0, 1.0}, headHeight);
        if (!head) return head;
        const auto shank = kernel::KernelAdapter::MakeCylinder(d * 0.5, len, {{0.0, 0.0, -len}, {0.0, 0.0, 1.0}});
        if (!shank) return shank;
        return kernel::KernelAdapter::Boolean(head.value, shank.value, kernel::BooleanOp::Fuse);
    }
    case FastenerType::SocketHeadCapScrew: {
        const auto head = kernel::KernelAdapter::MakeCylinder(d * 0.75, d, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}});
        if (!head) return head;
        const auto shank = kernel::KernelAdapter::MakeCylinder(d * 0.5, len, {{0.0, 0.0, -len}, {0.0, 0.0, 1.0}});
        if (!shank) return shank;
        const auto body = kernel::KernelAdapter::Boolean(head.value, shank.value, kernel::BooleanOp::Fuse);
        if (!body) return body;
        const auto sockFace = makeHexFace(d * 0.75, d * 0.35);
        if (!sockFace) return sockFace;
        const auto sockTool = kernel::KernelAdapter::Extrude(sockFace.value, {0.0, 0.0, 1.0}, d * 0.8);
        if (!sockTool) return sockTool;
        return kernel::KernelAdapter::Boolean(body.value, sockTool.value, kernel::BooleanOp::Cut);
    }
    case FastenerType::HexNut: {
        const auto hexFace = makeHexFace(acrossFlats, 0.0);
        if (!hexFace) return hexFace;
        const double nutH = 0.8 * d;
        const auto body = kernel::KernelAdapter::Extrude(hexFace.value, {0.0, 0.0, 1.0}, nutH);
        if (!body) return body;
        const auto bore = kernel::KernelAdapter::MakeCylinder(d * 0.5, nutH + 2.0, {{0.0, 0.0, -1.0}, {0.0, 0.0, 1.0}});
        if (!bore) return bore;
        return kernel::KernelAdapter::Boolean(body.value, bore.value, kernel::BooleanOp::Cut);
    }
    case FastenerType::FlatWasher: {
        const double outerR = d * 1.1;
        const double innerR = d * 0.55;
        const double t = std::max(0.5, d * 0.16);
        const auto outer = kernel::KernelAdapter::MakeCylinder(outerR, t);
        if (!outer) return outer;
        const auto inner = kernel::KernelAdapter::MakeCylinder(innerR, t + 2.0, {{0.0, 0.0, -1.0}, {0.0, 0.0, 1.0}});
        if (!inner) return inner;
        return kernel::KernelAdapter::Boolean(outer.value, inner.value, kernel::BooleanOp::Cut);
    }
    }
    return kernel::Result<kernel::Shape>::Failure("GenerateFastener: unsupported fastener type");
}

} // namespace spark3d::assembly
