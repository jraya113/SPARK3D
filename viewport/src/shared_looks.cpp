#include "shared_looks.hpp"

#include "display_shape.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <vtkAlgorithm.h>
#include <vtkNew.h>
#include <vtkPolyData.h>

namespace spark3d::viewport {

std::shared_ptr<const SharedLook> SharedLooks::Of(const BodyGeometry& body) {
    const auto* origin = kernel::OriginOf(body.shape);
    if (!origin) {
        return nullptr;
    }
    auto& known = known_[origin->original.Impl().get()];
    if (auto shared = known.lock()) {
        return shared;
    }
    auto made = std::make_shared<SharedLook>();
    made->original = origin->original;
    made->occtShape = body.display ? kernel::OcctShape(body.display) : CopyForDisplay(origin->original);
    if (made->occtShape.IsNull()) {
        return nullptr;
    }
    vtkNew<IVtkTools_ShapeDataSource> source;
    source->SetShape(new IVtkOCC_Shape(made->occtShape));
    const auto faces = FacesOf(source, kernel::IsMesh(origin->original));
    const auto edges = EdgesOf(source);
    faces->Update();
    edges->Update();
    made->faces = vtkPolyData::SafeDownCast(faces->GetOutputDataObject(0));
    made->edges = vtkPolyData::SafeDownCast(edges->GetOutputDataObject(0));
    known = made;
    return made;
}

void SharedLooks::DropUnused() {
    std::erase_if(known_, [](const auto& known) { return known.second.expired(); });
}

} // namespace spark3d::viewport
