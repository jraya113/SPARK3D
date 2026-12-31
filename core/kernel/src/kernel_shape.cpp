#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include "placed_copy.hpp"
#include "shape_impl.hpp"

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <TopoDS_Shape.hxx>

#include <memory>
#include <utility>

namespace spark3d::kernel {

BoundingBox BoundsOf(const TopoDS_Shape& shape) {
    BoundingBox bb{};
    Bnd_Box box;
    if (IsMesh(WrapShape(shape))) {
        BRepBndLib::Add(shape, box, true); // Triangles are all that a mesh has.
        box.SetGap(0.0);
    } else {
        BRepBndLib::AddOptimal(shape, box, false, false);
    }
    if (box.IsVoid()) {
        return bb;
    }
    double xmin = 0.0;
    double ymin = 0.0;
    double zmin = 0.0;
    double xmax = 0.0;
    double ymax = 0.0;
    double zmax = 0.0;
    box.Get(xmin, ymin, zmin, xmax, ymax, zmax);
    bb.min = {xmin, ymin, zmin};
    bb.max = {xmax, ymax, zmax};
    return bb;
}

Shape::Shape(std::shared_ptr<const ShapeImpl> impl) noexcept
    : impl_(std::move(impl)) {}

bool Shape::IsNull() const noexcept {
    return !impl_ || impl_->shape.IsNull();
}

const TopoDS_Shape& OcctShape(const Shape& shape) noexcept {
    return UnwrapShape(shape);
}

Shape FromOcctShape(const TopoDS_Shape& shape) {
    return shape.IsNull() ? Shape() : WrapShape(shape);
}

} // namespace spark3d::kernel
