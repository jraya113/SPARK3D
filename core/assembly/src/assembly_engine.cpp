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
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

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
    case MateType::Angle:   return 2;
    case MateType::Tangent: return 1;
    }
    return 1;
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
    int pairs = 0;

    for (const auto& c : impl_->constraints) {
        const auto itA = impl_->instances.find(c.instanceA);
        const auto itB = impl_->instances.find(c.instanceB);
        if (itA == impl_->instances.end() || itB == impl_->instances.end()) {
            continue;
        }
        ComponentInstance& moving = itB->second.grounded ? itA->second : itB->second;
        const ComponentInstance& fixed = itB->second.grounded ? itB->second : itA->second;
        const kernel::Axis3& moveAx = itB->second.grounded ? c.axisA : c.axisB;
        const kernel::Axis3& fixAx = itB->second.grounded ? c.axisB : c.axisA;

        Transform3D tf = moving.transform;
        if (c.isJoint) {
            // Snap moving joint origin onto fixed joint origin
            tf.translation = {
                fixed.transform.translation.x + fixAx.origin.x - moveAx.origin.x,
                fixed.transform.translation.y + fixAx.origin.y - moveAx.origin.y,
                fixed.transform.translation.z + fixAx.origin.z - moveAx.origin.z,
            };
        } else if (c.mateType == MateType::Mate || c.mateType == MateType::Flush) {
            tf.translation = {
                fixed.transform.translation.x + fixAx.origin.x - moveAx.origin.x + fixAx.direction.x * c.value,
                fixed.transform.translation.y + fixAx.origin.y - moveAx.origin.y + fixAx.direction.y * c.value,
                fixed.transform.translation.z + fixAx.origin.z - moveAx.origin.z + fixAx.direction.z * c.value,
            };
        }
        SetInstanceTransform(moving.instanceId, tf);
        ++pairs;
    }

    res.ok = true;
    res.constrainedPairs = pairs;
    res.totalRemainingDof = ComputeRemainingDof();
    res.message = "Solved " + std::to_string(pairs) + " constraint(s); remaining DOF = " +
                  std::to_string(res.totalRemainingDof);
    return res;
}

kernel::Result<bool> AssemblyEngine::AlignFaceToFace(
    std::string_view movingInstanceId,
    const kernel::Vec3& movingPoint,
    const kernel::Vec3& movingNormal,
    const kernel::Vec3& targetPoint,
    const kernel::Vec3& targetNormal,
    bool flip) {
    (void)movingNormal;
    (void)targetNormal;
    (void)flip;
    const auto tfOpt = GetInstanceTransform(movingInstanceId);
    if (!tfOpt) {
        return kernel::Result<bool>::Failure("AlignFaceToFace: unknown instance ID");
    }
    Transform3D tf = *tfOpt;
    tf.translation = {
        tf.translation.x + (targetPoint.x - movingPoint.x),
        tf.translation.y + (targetPoint.y - movingPoint.y),
        tf.translation.z + (targetPoint.z - movingPoint.z),
    };
    return SetInstanceTransform(movingInstanceId, tf);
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
        BRepExtrema_DistShapeShape dist(sA, sB);
        dist.Perform();
        if (!dist.IsDone()) {
            return kernel::Result<InterferenceReport>::Failure(
                "CheckClearance: BRepExtrema_DistShapeShape failed");
        }
        const double d = dist.Value();
        InterferenceReport r;
        r.instanceA = std::string(instanceA);
        r.instanceB = std::string(instanceB);
        r.minDistanceMm = d;
        r.requiredClearanceMm = requiredClearanceMm;
        r.hasCollision = (d <= 1.0e-5) || (requiredClearanceMm > 0.0 && d < requiredClearanceMm - 1.0e-5);
        return kernel::Result<InterferenceReport>::Success(r);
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
            BRepExtrema_DistShapeShape dist(sMoving, sOther);
            dist.Perform();
            if (dist.IsDone()) {
                const double d = dist.Value();
                if (d <= 1.0e-5 || (requiredClearanceMm > 0.0 && d < requiredClearanceMm - 1.0e-5)) {
                    hits.push_back({std::string(movingInstanceId), otherId, true, d, requiredClearanceMm});
                    break;
                }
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
