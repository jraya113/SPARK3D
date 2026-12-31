#include "placed_copy.hpp"

#include "shape_impl.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace spark3d::kernel {

namespace {

using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

/// How many turned versions of one shape are remembered. A part that is turned by hand has a new one in each picture.
constexpr std::size_t kMostTurns = 64;

Vec3 Moved(const gp_Trsf& place, const Vec3& point) {
    gp_XYZ p(point.x, point.y, point.z);
    place.Transforms(p);
    return {p.X(), p.Y(), p.Z()};
}

Vec3 Turned(const gp_Trsf& place, const Vec3& direction) {
    const gp_XYZ d = gp_XYZ(direction.x, direction.y, direction.z).Multiplied(place.HVectorialPart());
    return {d.X(), d.Y(), d.Z()};
}

/// True when every axis turns into an axis. The box around something then turns along with it.
bool KeepsBoxes(const gp_Trsf& place) {
    constexpr double kExact = 1.0e-14;
    for (int row = 1; row <= 3; ++row) {
        for (int column = 1; column <= 3; ++column) {
            const double value = std::abs(place.Value(row, column));
            if (value > kExact && std::abs(value - 1.0) > kExact) {
                return false;
            }
        }
    }
    return true;
}

BoundingBox MovedBox(const gp_Trsf& place, const BoundingBox& box) {
    const Vec3 a = Moved(place, box.min);
    const Vec3 b = Moved(place, box.max);
    return {{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}};
}

BoundingBox Shifted(const BoundingBox& box, const gp_XYZ& by) {
    return {{box.min.x + by.X(), box.min.y + by.Y(), box.min.z + by.Z()}, {box.max.x + by.X(), box.max.y + by.Y(), box.max.z + by.Z()}};
}

std::array<double, 9> TurnOf(const gp_Trsf& place) {
    std::array<double, 9> turn{};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            turn[static_cast<std::size_t>(3 * row + column)] = place.Value(row + 1, column + 1);
        }
    }
    return turn;
}

/// The faces, the edges and the box of a shape, measured now.
ShapeMeasures::Boxes BoxesOf(const TopoDS_Shape& shape) {
    ShapeMeasures::Boxes boxes;
    const auto each = [&shape](TopAbs_ShapeEnum kind, std::vector<BoundingBox>& out) {
        ShapeMap parts;
        TopExp::MapShapes(shape, kind, parts);
        for (int i = 1; i <= parts.Extent(); ++i) {
            out.push_back(BoundsOf(parts.FindKey(i)));
        }
    };
    each(TopAbs_FACE, boxes.faces);
    each(TopAbs_EDGE, boxes.edges);
    // The box around everything is the one around these, unless there are points that no edge has.
    ShapeMap corners;
    TopExp::MapShapes(shape, TopAbs_VERTEX, corners);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> edgesOf;
    TopExp::MapShapesAndAncestors(shape, TopAbs_VERTEX, TopAbs_EDGE, edgesOf);
    if (boxes.edges.empty() || edgesOf.Extent() != corners.Extent() ||
        std::any_of(edgesOf.begin(), edgesOf.end(), [](const auto& edges) { return edges.IsEmpty(); })) {
        boxes.whole = BoundsOf(shape);
        return boxes;
    }
    boxes.whole = boxes.edges.front();
    for (const auto* list : {&boxes.faces, &boxes.edges}) {
        for (const auto& box : *list) {
            boxes.whole.min = {std::min(boxes.whole.min.x, box.min.x), std::min(boxes.whole.min.y, box.min.y), std::min(boxes.whole.min.z, box.min.z)};
            boxes.whole.max = {std::max(boxes.whole.max.x, box.max.x), std::max(boxes.whole.max.y, box.max.y), std::max(boxes.whole.max.z, box.max.z)};
        }
    }
    return boxes;
}

/// The boxes of a copy.
ShapeMeasures::Boxes BoxesOfCopy(const ShapeImpl& copy) {
    const gp_Trsf& place = copy.origin->place;
    const Shape& source = copy.origin->original;
    const ShapeImpl& original = *source.Impl();
    const gp_XYZ shift = place.TranslationPart();
    ShapeMeasures::Boxes boxes;
    const bool keeps = KeepsBoxes(place);
    const auto turn = TurnOf(place);
    bool known = false;
    if (keeps) {
        const auto whole = KernelAdapter::ComputeBoundingBox(source);
        if (!whole) {
            return BoxesOf(copy.shape);
        }
        boxes.whole = whole.value;
        for (const auto& face : KernelAdapter::EnumerateFaces(source)) {
            boxes.faces.push_back(face.bounds);
        }
        for (const auto& edge : KernelAdapter::EnumerateEdges(source)) {
            boxes.edges.push_back(edge.bounds);
        }
        known = true;
    } else {
        const std::scoped_lock lock(original.measures.busy);
        if (const auto found = original.measures.turned.find(turn); found != original.measures.turned.end()) {
            boxes = found->second;
            known = true;
        }
    }
    if (!known) {
        boxes = BoxesOf(copy.shape);
        ShapeMeasures::Boxes atOrigin = boxes;
        for (auto* list : {&atOrigin.faces, &atOrigin.edges}) {
            for (auto& box : *list) {
                box = Shifted(box, shift.Reversed());
            }
        }
        atOrigin.whole = Shifted(atOrigin.whole, shift.Reversed());
        const std::scoped_lock lock(original.measures.busy);
        if (original.measures.turned.size() >= kMostTurns) {
            original.measures.turned.clear();
        }
        original.measures.turned.emplace(turn, std::move(atOrigin));
        return boxes;
    }
    const auto here = [&](const BoundingBox& box) { return keeps ? MovedBox(place, box) : Shifted(box, shift); };
    for (auto* list : {&boxes.faces, &boxes.edges}) {
        for (auto& box : *list) {
            box = here(box);
        }
    }
    boxes.whole = here(boxes.whole);
    return boxes;
}

/// Runs `measure` on the measurements of a copy and hides what goes wrong, because then the shape itself is measured.
template <typename Measure>
auto OfCopy(const Shape& shape, const Measure& measure) -> decltype(measure(*shape.Impl())) {
    if (!shape.Impl() || !shape.Impl()->origin) {
        return std::nullopt;
    }
    try {
        return measure(*shape.Impl());
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

const ShapeMeasures::Boxes& BoxesIn(const ShapeImpl& copy) {
    const std::scoped_lock lock(copy.measures.busy);
    if (!copy.measures.boxes) {
        copy.measures.boxes = BoxesOfCopy(copy);
    }
    return *copy.measures.boxes; // Never changes again.
}

} // namespace

bool IsWithoutLength(const TopoDS_Shape& edge) {
    return BRep_Tool::Degenerated(TopoDS::Edge(edge));
}

std::optional<std::vector<FaceInfo>> FacesOfCopy(const Shape& shape) {
    return OfCopy(shape, [](const ShapeImpl& copy) -> std::optional<std::vector<FaceInfo>> {
        const Shape& source = copy.origin->original;
        auto faces = KernelAdapter::EnumerateFaces(source);
        const auto& boxes = BoxesIn(copy).faces;
        if (boxes.size() != faces.size()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < faces.size(); ++i) {
            faces[i].centroid = Moved(copy.origin->place, faces[i].centroid);
            faces[i].center = Moved(copy.origin->place, faces[i].center);
            faces[i].normal = Turned(copy.origin->place, faces[i].normal);
            faces[i].bounds = boxes[i];
        }
        return faces;
    });
}

std::optional<std::vector<EdgeInfo>> EdgesOfCopy(const Shape& shape) {
    return OfCopy(shape, [](const ShapeImpl& copy) -> std::optional<std::vector<EdgeInfo>> {
        const Shape& source = copy.origin->original;
        auto edges = KernelAdapter::EnumerateEdges(source);
        const auto& boxes = BoxesIn(copy).edges;
        if (boxes.size() != edges.size()) {
            return std::nullopt;
        }
        // EnumerateEdges leaves the ends of an edge without a length at the origin.
        ShapeMap map;
        TopExp::MapShapes(copy.shape, TopAbs_EDGE, map);
        const gp_Trsf& place = copy.origin->place;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            EdgeInfo& edge = edges[i];
            edge.midpoint = Moved(place, edge.midpoint);
            if (!IsWithoutLength(map.FindKey(static_cast<int>(i) + 1))) {
                edge.start = Moved(place, edge.start);
                edge.end = Moved(place, edge.end);
            }
            if (edge.curveType == EdgeCurveType::Circle) {
                edge.center = Moved(place, edge.center);
                edge.axis = Turned(place, edge.axis);
            }
            edge.bounds = boxes[i];
        }
        return edges;
    });
}

std::optional<double> VolumeOfCopy(const Shape& shape) {
    return OfCopy(shape, [](const ShapeImpl& copy) -> std::optional<double> {
        const auto volume = KernelAdapter::ComputeVolume(copy.origin->original);
        return volume ? std::optional(volume.value) : std::nullopt;
    });
}

std::optional<BoundingBox> BoundsOfCopy(const Shape& shape) {
    return OfCopy(shape, [](const ShapeImpl& copy) -> std::optional<BoundingBox> { return BoxesIn(copy).whole; });
}

Result<Shape> PlaceCopy(const Shape& shape, const Plane3& frame) {
    auto placed = PlaceOnFrame(shape, frame);
    if (!placed) {
        return placed;
    }
    try {
        gp_Trsf place;
        place.SetTransformation(gp_Ax3(gp_Pnt(frame.origin.x, frame.origin.y, frame.origin.z), gp_Dir(frame.normal.x, frame.normal.y, frame.normal.z),
                                       gp_Dir(frame.xDir.x, frame.xDir.y, frame.xDir.z)),
                                gp_Ax3());
        auto copy = std::make_shared<ShapeImpl>();
        copy->shape = UnwrapShape(placed.value);
        // A copy of a copy comes from the same original.
        const auto& before = shape.Impl()->origin;
        copy->origin = std::make_shared<const CopyOrigin>(before ? CopyOrigin{before->original, place.Multiplied(before->place)} : CopyOrigin{shape, place});
        return Result<Shape>::Success(Shape(std::move(copy)));
    } catch (const Standard_Failure&) {
        return placed; // Only without what makes it quick.
    }
}

std::vector<Result<Shape>> PlaceCopies(const std::vector<CopyToPlace>& wanted) {
    std::vector<Result<Shape>> made(wanted.size());
    std::atomic<std::size_t> next{0};
    const auto work = [&]() {
        for (std::size_t i = next++; i < wanted.size(); i = next++) {
            made[i] = PlaceCopy(wanted[i].shape, wanted[i].place);
            if (made[i]) {
                static_cast<void>(BoundsOfCopy(made[i].value));
            }
        }
    };
    const std::size_t helpers = wanted.size() < 8 ? 0 : std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16) - 1;
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < helpers; ++i) {
        try {
            threads.emplace_back(work);
        } catch (const std::system_error&) {
            break; // This thread does the rest.
        }
    }
    work();
    for (auto& thread : threads) {
        thread.join();
    }
    return made;
}

std::optional<Plane3> WayToCopy(const Shape& shape, const Shape& copy) {
    if (shape.IsNull() || copy.IsNull()) {
        return std::nullopt;
    }
    const auto originalOf = [](const Shape& s) { return s.Impl()->origin ? s.Impl()->origin->original.Impl() : s.Impl(); };
    if (originalOf(shape) != originalOf(copy)) {
        return std::nullopt;
    }
    try {
        const auto placeOf = [](const Shape& s) { return s.Impl()->origin ? s.Impl()->origin->place : gp_Trsf(); };
        const gp_Trsf way = placeOf(copy).Multiplied(placeOf(shape).Inverted());
        return Plane3{Moved(way, {}), Turned(way, {0.0, 0.0, 1.0}), Turned(way, {1.0, 0.0, 0.0})};
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

const CopyOrigin* OriginOf(const Shape& shape) noexcept {
    return shape.Impl() ? shape.Impl()->origin.get() : nullptr;
}

} // namespace spark3d::kernel
