#include "spark3d/document/form_from_mesh.hpp"

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::document {

kernel::Result<FormOfMesh> FormFromMesh(const kernel::Shape& mesh, int faces, bool keepEdges) {
    using Out = kernel::Result<FormOfMesh>;
    const auto triangles = kernel::MeshFromShape(mesh);
    if (!triangles) {
        return Out::Failure(triangles.error);
    }
    auto net = meshedit::QuadsOver(triangles.value, faces, keepEdges);
    if (!net) {
        return Out::Failure(net.error);
    }
    auto cage = freeform::CageThrough(std::move(net.value.points), std::move(net.value.faces), std::move(net.value.sharp));
    if (!cage) {
        return Out::Failure(cage.error);
    }
    FormOfMesh out{std::move(cage.value)};
    const meshedit::DistanceField surface(triangles.value);
    for (const auto& p : freeform::PointsOnBody(out.cage)) {
        out.farthest = std::max(out.farthest, surface.NearestTo(p).distance);
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
