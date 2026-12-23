// Features that change meshes.
#include "mesh_operations.hpp"

#include "feature_support.hpp"
#include "surface_operations.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <vector>

namespace spark3d::document {

using namespace support;

namespace {

using kernel::Triangles;

bool IsOn(const FeatureNode& f, const char* name, bool fallback) {
    return Get(f, name, fallback ? 1.0 : 0.0) != 0.0;
}

kernel::Result<Triangles> TrianglesOfBody(const std::string& id, const FeatureContext& context) {
    const BodyView body = context.findBody(id);
    return body.shape ? kernel::MeshFromShape(*body.shape) : kernel::Result<Triangles>::Failure(BodyMissing(id));
}

kernel::Result<Triangles> Combined(const FeatureNode& f, const FeatureContext& context, Triangles mesh) {
    using Out = kernel::Result<Triangles>;
    if (f.toolBodyIds.empty()) {
        return Out::Failure("Select the other bodies");
    }
    for (const auto& id : f.toolBodyIds) {
        if (id == f.targetBodyId) {
            return Out::Failure("Select other bodies than the first one");
        }
        const auto tool = TrianglesOfBody(id, context);
        if (!tool) {
            return tool;
        }
        auto next = meshedit::CombineMeshes(mesh, tool.value, f.booleanOp);
        if (!next) {
            return next;
        }
        mesh = std::move(next.value);
    }
    return Out::Success(std::move(mesh));
}

kernel::Result<Triangles> CutAtPlane(const FeatureNode& f, const FeatureContext& context, const Triangles& mesh) {
    auto plane = ToolPlane(f, context, StandardPlane::XY);
    if (!plane) {
        return kernel::Result<Triangles>::Failure(plane.error);
    }
    plane.value.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
    if (IsOn(f, param::kFlipped, false)) {
        plane.value.normal = plane.value.normal * -1.0;
    }
    return meshedit::CutMesh(mesh, plane.value, IsOn(f, param::kClosed, true));
}

kernel::Result<Triangles> Textured(const FeatureNode& f, const Triangles& mesh) {
    using Out = kernel::Result<Triangles>;
    if (f.places.empty()) {
        return Out::Failure("Click where the middle of the texture goes");
    }
    const int pattern = GetInt(f, param::kPattern, static_cast<int>(meshedit::TexturePattern::Bumps));
    if (pattern < 0 || pattern > static_cast<int>(meshedit::TexturePattern::Waves)) {
        return Out::Failure("Unknown texture");
    }
    meshedit::Texture texture;
    texture.pattern = static_cast<meshedit::TexturePattern>(pattern);
    if (f.heights) {
        texture.picture = *f.heights;
    }
    texture.place = f.places.front();
    texture.width = Get(f, param::kWidth, 20.0);
    texture.height = Get(f, param::kHeight, 20.0);
    texture.angleDeg = Get(f, param::kAngleDeg, 0.0);
    texture.depth = Get(f, param::kDepth, 0.5);
    texture.spacing = Get(f, param::kSpacing, 3.0);
    texture.size = Get(f, param::kShare, 0.8);
    texture.endSize = Get(f, param::kShare2, texture.size);
    texture.detail = Get(f, param::kDetail, 0.0);
    return meshedit::AddTexture(mesh, texture);
}

kernel::Result<Triangles> Changed(const FeatureNode& f, const FeatureContext& context, const Triangles& mesh) {
    using Out = kernel::Result<Triangles>;
    const bool keepEdges = IsOn(f, param::kKeepEdges, true);
    switch (static_cast<MeshOperation>(GetInt(f, param::kKind, 0))) {
    case MeshOperation::Combine: return Combined(f, context, mesh);
    case MeshOperation::Cut: return CutAtPlane(f, context, mesh);
    case MeshOperation::Shell:
        return meshedit::ShellMesh(mesh, Get(f, param::kThickness, 2.0),
                                   IsOn(f, param::kOutside, false) ? meshedit::ShellSide::Outside : meshedit::ShellSide::Inside,
                                   Get(f, param::kDetail, 0.0));
    case MeshOperation::Smooth: return meshedit::SmoothMesh(mesh, GetInt(f, param::kPasses, 10), keepEdges);
    case MeshOperation::Remesh: return meshedit::RemeshMesh(mesh, Get(f, param::kLength, 2.0), keepEdges);
    case MeshOperation::Reduce: {
        const int count = GetInt(f, param::kCount, 10000);
        if (count < 4) {
            return Out::Failure("Enter at least 4 triangles");
        }
        if (static_cast<std::size_t>(count) >= mesh.corners.size()) {
            return Out::Failure("The mesh has only " + std::to_string(mesh.corners.size()) + " triangles");
        }
        return Out::Success(kernel::SimplifyMesh(mesh, static_cast<std::size_t>(count)));
    }
    case MeshOperation::Repair: return meshedit::RepairMesh(mesh);
    case MeshOperation::Rebuild: return meshedit::RebuildMesh(mesh, Get(f, param::kDetail, 0.0));
    case MeshOperation::EraseAndFill: return meshedit::EraseAndFill(mesh, f.places, Get(f, param::kRadius, 5.0));
    case MeshOperation::Bridge:
        return f.places.size() == 2 ? meshedit::BridgeOpenings(mesh, f.places[0], f.places[1])
                                    : Out::Failure("Click the two openings to join");
    case MeshOperation::Texture: return Textured(f, mesh);
    case MeshOperation::FromSolid: break;
    }
    return Out::Failure("Unknown change of a mesh");
}

} // namespace

Outcome ChangeMesh(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const bool isMesh = kernel::IsMesh(*body.shape);
    if (static_cast<MeshOperation>(GetInt(f, param::kKind, 0)) == MeshOperation::FromSolid) {
        if (isMesh) {
            return Fail("The body is a mesh already");
        }
        const auto made = kernel::MeshFromShape(*body.shape, Get(f, param::kDetail, 0.0));
        return made ? Done(kernel::MakeMeshShape(made.value)) : Fail(made.error);
    }
    if (!isMesh) {
        return Fail("Select a mesh. A solid can be converted to one");
    }
    const auto made = Changed(f, context, kernel::TrianglesOf(*body.shape));
    if (!made) {
        return Fail(made.error);
    }
    auto outcome = Done(kernel::MakeMeshShape(made.value));
    if (outcome && static_cast<MeshOperation>(GetInt(f, param::kKind, 0)) == MeshOperation::Combine &&
        !IsOn(f, param::kKeepTools, false)) {
        outcome.value.removedBodyIds = f.toolBodyIds;
    }
    return outcome;
}

} // namespace spark3d::document
