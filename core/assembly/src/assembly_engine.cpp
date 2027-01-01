#include "spark3d/assembly/assembly_engine.hpp"

#include "assembly_engine_impl.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::assembly {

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
    // A copy, because the document tool would take two parts with the same shape for one.
    const TopoDS_Shape occt = BRepBuilderAPI_Copy(kernel::OcctShape(shape), true, true).Shape();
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
    return kernel::Result<kernel::Shape>::Success(kernel::FromOcctShape(moved));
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
