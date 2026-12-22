#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>

#include <memory>
#include <utility>

namespace spark3d::kernel {

/// Private to core/kernel, so that Open CASCADE headers stay out of its public interface.
struct ShapeImpl {
    TopoDS_Shape shape;
};

inline Shape WrapShape(const TopoDS_Shape& shape) {
    auto impl = std::make_shared<ShapeImpl>();
    impl->shape = shape;
    return Shape(std::move(impl));
}

inline const TopoDS_Shape& UnwrapShape(const Shape& shape) {
    static const TopoDS_Shape kNullShape;
    return shape.Impl() ? shape.Impl()->shape : kNullShape;
}

} // namespace spark3d::kernel
