#include "spark3d/kernel/shape_groups.hpp"

#include "shape_impl.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <NCollection_IndexedMap.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>

namespace spark3d::kernel {

namespace {

/// The faces or edges of all copies, numbered as in the group.
template <typename Info>
std::optional<std::vector<Info>> Joined(const std::vector<Shape>& copies, const TopoDS_Shape& group, TopAbs_ShapeEnum kind,
                                        std::vector<Info> (*list)(const Shape&)) {
    std::vector<Info> all;
    for (const auto& copy : copies) {
        auto some = list(copy);
        std::ranges::move(some, std::back_inserter(all));
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> map;
    TopExp::MapShapes(group, kind, map);
    if (static_cast<std::size_t>(map.Extent()) != all.size()) {
        return std::nullopt; // Two of them share something.
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i].index = static_cast<int>(i);
    }
    return all;
}

} // namespace

Result<Shape> GroupCopies(const std::vector<Shape>& copies) {
    auto group = MakeCompound(copies);
    if (!group || std::ranges::any_of(copies, [](const Shape& copy) { return !copy.Impl()->origin; })) {
        return group;
    }
    double volume = 0.0;
    bool isValid = true;
    std::optional<BoundingBox> whole;
    for (const auto& copy : copies) {
        const auto one = KernelAdapter::ComputeVolume(copy);
        const auto box = KernelAdapter::ComputeBoundingBox(copy);
        if (!one || !box) {
            return group; // It is measured itself.
        }
        volume += one.value;
        isValid = isValid && KernelAdapter::Validate(copy).isValid;
        const auto& [low, high] = box.value;
        whole = !whole ? box.value
                       : BoundingBox{{std::min(whole->min.x, low.x), std::min(whole->min.y, low.y), std::min(whole->min.z, low.z)},
                                     {std::max(whole->max.x, high.x), std::max(whole->max.y, high.y), std::max(whole->max.z, high.z)}};
    }
    const auto& shape = UnwrapShape(group.value);
    auto faces = Joined<FaceInfo>(copies, shape, TopAbs_FACE, &KernelAdapter::EnumerateFaces);
    auto edges = Joined<EdgeInfo>(copies, shape, TopAbs_EDGE, &KernelAdapter::EnumerateEdges);
    auto& known = group.value.Impl()->measures; // Nobody else has the group yet.
    known.faces = std::move(faces);
    known.edges = std::move(edges);
    known.volume = volume;
    known.whole = whole;
    known.isValid = isValid;
    return group;
}

} // namespace spark3d::kernel
