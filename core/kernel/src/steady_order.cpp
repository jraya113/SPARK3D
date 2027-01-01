#include "steady_order.hpp"

#include "spark3d/kernel/face_order.hpp"

#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstddef>
#include <limits>
#include <utility>

namespace spark3d::kernel {

namespace {

thread_local bool tIsLibraryOrder = false;

} // namespace

LibraryFaceOrder::LibraryFaceOrder(bool isOn) : before_(std::exchange(tIsLibraryOrder, isOn)) {}

LibraryFaceOrder::~LibraryFaceOrder() {
    tIsLibraryOrder = before_;
}

bool LibraryFaceOrder::IsOn() noexcept {
    return tIsLibraryOrder;
}

} // namespace spark3d::kernel

namespace spark3d::kernel::detail {

namespace {

constexpr int kUnknown = std::numeric_limits<int>::max();

/// What says where a face stands in the list. Places are rounded, because the last digits can differ.
struct Rank {
    int known = kUnknown;
    std::vector<int> beside; // The known faces that share an edge with it
    std::array<double, 4> place{};

    friend auto operator<=>(const Rank&, const Rank&) = default;
};

std::vector<Rank> RanksOf(const ShapeMap& faces, const TopoDS_Shape& made, const std::vector<TopoDS_Shape>& known) {
    std::vector<Rank> ranks(static_cast<std::size_t>(faces.Extent()));
    const auto of = [&](const TopoDS_Shape& face) -> Rank& { return ranks.at(static_cast<std::size_t>(faces.FindIndex(face) - 1)); };
    int next = 0;
    for (const TopoDS_Shape& face : known) {
        if (faces.Contains(face) && of(face).known == kUnknown) {
            of(face).known = next++;
        }
    }
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(made, TopAbs_EDGE, TopAbs_FACE, neighbours);
    for (int i = 1; i <= neighbours.Extent(); ++i) {
        for (const TopoDS_Shape& face : neighbours(i)) {
            for (const TopoDS_Shape& other : neighbours(i)) {
                if (of(face).known == kUnknown && of(other).known != kUnknown) {
                    of(face).beside.push_back(of(other).known);
                }
            }
        }
    }
    for (int i = 1; i <= faces.Extent(); ++i) {
        Rank& rank = ranks[static_cast<std::size_t>(i - 1)];
        if (rank.known != kUnknown) {
            continue;
        }
        std::ranges::sort(rank.beside);
        GProp_GProps area;
        BRepGProp::SurfaceProperties(faces(i), area);
        const gp_Pnt center = area.CentreOfMass();
        const auto rounded = [](double value) { return std::round(value * 1.0e5); };
        rank.place = {rounded(center.X()), rounded(center.Y()), rounded(center.Z()), rounded(area.Mass())};
    }
    return ranks;
}

/// A container with the same parts, sorted by the first face that is in them.
TopoDS_Shape Sorted(const TopoDS_Shape& container, const ShapeMap& faces, const std::vector<Rank>& ranks, Rank& first) {
    if (container.ShapeType() == TopAbs_FACE) {
        first = ranks.at(static_cast<std::size_t>(faces.FindIndex(container) - 1));
        return container;
    }
    struct Part {
        Rank rank;
        TopoDS_Shape shape;
    };
    std::vector<Part> parts;
    for (TopoDS_Iterator it(container, false, false); it.More(); it.Next()) {
        Part part;
        part.shape = it.Value().ShapeType() <= TopAbs_FACE ? Sorted(it.Value(), faces, ranks, part.rank) : it.Value();
        parts.push_back(std::move(part));
    }
    std::ranges::stable_sort(parts, {}, &Part::rank);
    TopoDS_Shape sorted = container.EmptyCopied();
    sorted.Location(TopLoc_Location());
    sorted.Orientation(TopAbs_FORWARD);
    const BRep_Builder builder;
    for (const Part& part : parts) {
        builder.Add(sorted, part.shape);
    }
    sorted.Location(container.Location());
    sorted.Orientation(container.Orientation());
    sorted.Closed(container.Closed());
    if (!parts.empty()) {
        first = parts.front().rank;
    }
    return sorted;
}

} // namespace

TopoDS_Shape ListedLike(const TopoDS_Shape& made, const std::vector<TopoDS_Shape>& known) {
    if (LibraryFaceOrder::IsOn() || made.IsNull() || made.ShapeType() >= TopAbs_FACE) {
        return made;
    }
    // Without the places of the containers, a face is another one. The library leaves them where they are made.
    for (TopoDS_Shape part = made; part.ShapeType() < TopAbs_FACE;) {
        const TopoDS_Iterator it(part, false, false);
        if (!part.Location().IsIdentity() || !it.More()) {
            return made;
        }
        part = it.Value();
    }
    ShapeMap faces;
    TopExp::MapShapes(made, TopAbs_FACE, faces);
    Rank first;
    return Sorted(made, faces, RanksOf(faces, made, known), first);
}

} // namespace spark3d::kernel::detail
