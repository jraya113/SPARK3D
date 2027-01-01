#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>

#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

class gp_Trsf;

namespace spark3d::kernel {

struct CopyOrigin; // See occt_shape.hpp

/// What was already measured on a shape. For copies see placed_copy.cpp.
struct ShapeMeasures {
    struct Boxes {
        std::vector<BoundingBox> faces;
        std::vector<BoundingBox> edges;
        BoundingBox whole{};
    };
    std::mutex busy;
    std::optional<std::vector<FaceInfo>> faces;
    std::optional<std::vector<EdgeInfo>> edges;
    std::optional<double> volume;
    std::optional<BoundingBox> whole;
    std::optional<bool> isValid;
    std::optional<Boxes> boxes; // Of a copy
    std::map<std::array<double, 9>, Boxes> turned; // Of copies that are turned like this but not moved
};

/// Private to core/kernel, so that Open CASCADE headers stay out of its public interface.
struct ShapeImpl {
    TopoDS_Shape shape;
    std::shared_ptr<const CopyOrigin> origin{}; // Of a copy that PlaceCopy made
    mutable ShapeMeasures measures{};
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

/// Open CASCADE moves the triangles of a shape, but it neither scales nor mirrors them.
[[nodiscard]] Result<Shape> TransformedMesh(const Shape& mesh, const gp_Trsf& transform);

} // namespace spark3d::kernel
