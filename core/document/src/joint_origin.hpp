#pragma once

#include "feature_operations.hpp"
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/component.hpp"

#include <functional>
#include <string>

namespace spark3d::document {

/// A face or an edge, by its number in a shape.
struct ShapeItem {
    const kernel::Shape* shape = nullptr;
    bool isEdge = false;
    int index = -1;
};

/// The face or edge in the coordinates of the part, which stay the same wherever it is placed.
[[nodiscard]] kernel::Result<ShapeItem> FindItem(const ComponentPart& part, const std::string& bodyId, const std::string& itemId);
[[nodiscard]] kernel::Result<ShapeItem> FindItem(const BodyView& body, const std::string& itemId);

/// What a constraint can hold on to there.
[[nodiscard]] kernel::Result<assembly::Datum> DatumOf(const kernel::Result<ShapeItem>& item);

/// Where a JointOrigin lies, in the coordinates of the shapes that `find` gives.
[[nodiscard]] kernel::Result<kernel::Plane3> FrameOf(
    const FeatureNode& origin, const std::function<kernel::Result<ShapeItem>(const std::string& itemId)>& find);

[[nodiscard]] assembly::Datum DatumAt(const kernel::Plane3& frame);

/// `frame` as it looks from `place`.
[[nodiscard]] kernel::Plane3 InPlace(const kernel::Plane3& place, const kernel::Plane3& frame);
/// The opposite: a frame of a part that lies at `place`, in the model.
[[nodiscard]] kernel::Plane3 FromPlace(const kernel::Plane3& place, const kernel::Plane3& frame);

} // namespace spark3d::document
