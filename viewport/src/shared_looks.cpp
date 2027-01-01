#include "shared_looks.hpp"

#include "display_shape.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <TopLoc_Location.hxx>
#include <vtkAlgorithm.h>
#include <vtkNew.h>
#include <vtkPolyData.h>

namespace spark3d::viewport {

TopoDS_Shape MovedShape(const SharedLook& look, const kernel::Shape& copy) {
    return look.occtShape.Moved(TopLoc_Location(kernel::OriginOf(copy)->place));
}

std::shared_ptr<const SharedLook> MakeLook(const kernel::Shape& original, const kernel::Shape& display) {
    auto made = std::make_shared<SharedLook>();
    made->original = original;
    made->occtShape = display ? kernel::OcctShape(display) : CopyForDisplay(original);
    if (made->occtShape.IsNull()) {
        return nullptr;
    }
    vtkNew<IVtkTools_ShapeDataSource> source;
    source->SetShape(new IVtkOCC_Shape(made->occtShape));
    const auto faces = FacesOf(source, kernel::IsMesh(original));
    const auto edges = EdgesOf(source);
    faces->Update();
    edges->Update();
    made->faces = vtkPolyData::SafeDownCast(faces->GetOutputDataObject(0));
    made->edges = vtkPolyData::SafeDownCast(edges->GetOutputDataObject(0));
    return made;
}

std::shared_ptr<const SharedLook> SharedLooks::Of(const BodyGeometry& body) {
    const auto* origin = kernel::OriginOf(body.shape);
    if (!origin) {
        return nullptr;
    }
    auto& known = known_[origin->original.Impl().get()];
    if (auto shared = known.lock()) {
        return shared;
    }
    auto made = PreparedLook(origin->original);
    if (!made) {
        made = MakeLook(origin->original, body.display);
    }
    known = made;
    return made;
}

void SharedLooks::DropUnused() {
    latest_.clear();
    std::erase_if(known_, [](const auto& known) { return known.second.expired(); });
}

} // namespace spark3d::viewport
