#include "topology_tracker.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_Map.hxx>
#include <Precision.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace spark3d::kernel::detail {

namespace {

bool LieInOneSurface(const TopoDS_Face& one, const TopoDS_Face& other) {
    constexpr double kAngle = 1.0e-9;
    const BRepAdaptor_Surface a(one);
    const BRepAdaptor_Surface b(other);
    if (a.GetType() != b.GetType()) {
        return false;
    }
    if (a.GetType() == GeomAbs_Plane) {
        return a.Plane().Axis().Direction().IsParallel(b.Plane().Axis().Direction(), kAngle) &&
               a.Plane().Distance(b.Plane().Location()) < Precision::Confusion();
    }
    return a.GetType() == GeomAbs_Cylinder &&
           std::abs(a.Cylinder().Radius() - b.Cylinder().Radius()) < Precision::Confusion() &&
           a.Cylinder().Axis().IsCoaxial(b.Cylinder().Axis(), kAngle, Precision::Confusion());
}

} // namespace

TopologyTracker::TopologyTracker(const TopoDS_Shape& original, TopologyHistory* out)
    : original_(original), out_(out) {
    if (out_ != nullptr) {
        *out_ = {};
        Start(TopAbs_FACE, faces_);
        Start(TopAbs_EDGE, edges_);
    }
}

void TopologyTracker::Apply(const BRepTools_History& step) {
    for (auto* images : {&faces_, &edges_}) {
        for (ShapeList& current : *images) {
            ShapeList next;
            for (const TopoDS_Shape& shape : current) {
                if (step.IsRemoved(shape)) {
                    continue;
                }
                const ShapeList& modified = step.Modified(shape);
                if (modified.IsEmpty()) {
                    next.Append(shape);
                }
                for (const TopoDS_Shape& image : modified) {
                    next.Append(image);
                }
            }
            current = next;
        }
    }
}

void TopologyTracker::SetFace(int index, const TopoDS_Shape& image) {
    if (out_ != nullptr) {
        ShapeList& images = faces_.at(static_cast<std::size_t>(index));
        images.Clear();
        images.Append(image);
    }
}

Result<Shape> TopologyTracker::Finish(Result<Shape> result) const {
    if (out_ != nullptr && result) {
        const TopoDS_Shape& shape = UnwrapShape(result.value);
        out_->faces = Indices(shape, TopAbs_FACE, faces_);
        out_->edges = Indices(shape, TopAbs_EDGE, edges_);
        MatchEdgesByNeighbours(shape);
    }
    return result;
}

NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> TopologyTracker::Dividers() const {
    NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> dividers;
    if (out_ == nullptr) {
        return dividers;
    }
    ShapeMap faceMap;
    TopExp::MapShapes(original_, TopAbs_FACE, faceMap);
    const Links neighbours = FacesOfEdges(original_);
    for (std::size_t i = 0; i < neighbours.size(); ++i) {
        if (neighbours[i].size() == 2 && LieInOneSurface(TopoDS::Face(faceMap.FindKey(neighbours[i][0] + 1)),
                                                         TopoDS::Face(faceMap.FindKey(neighbours[i][1] + 1)))) {
            for (const TopoDS_Shape& image : edges_[i]) {
                dividers.Add(image);
            }
        }
    }
    return dividers;
}

void TopologyTracker::Start(TopAbs_ShapeEnum type, Images& images) const {
    ShapeMap map;
    TopExp::MapShapes(original_, type, map);
    for (int i = 1; i <= map.Extent(); ++i) {
        images.emplace_back().Append(map.FindKey(i));
    }
}

TopologyTracker::Links TopologyTracker::Indices(const TopoDS_Shape& result, TopAbs_ShapeEnum type, const Images& images) {
    ShapeMap map;
    TopExp::MapShapes(result, type, map);
    Links links(images.size());
    for (std::size_t i = 0; i < images.size(); ++i) {
        for (const TopoDS_Shape& image : images[i]) {
            if (const int index = map.FindIndex(image); index > 0) {
                links[i].push_back(index - 1);
            }
        }
        std::sort(links[i].begin(), links[i].end());
        links[i].erase(std::unique(links[i].begin(), links[i].end()), links[i].end());
    }
    return links;
}

TopologyTracker::Links TopologyTracker::FacesOfEdges(const TopoDS_Shape& shape) {
    ShapeMap faceMap;
    ShapeMap edgeMap;
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapes(shape, TopAbs_FACE, faceMap);
    TopExp::MapShapes(shape, TopAbs_EDGE, edgeMap);
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, neighbours);
    Links links(static_cast<std::size_t>(edgeMap.Extent()));
    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        auto& faces = links[static_cast<std::size_t>(i - 1)];
        if (const ShapeList* found = neighbours.Seek(edgeMap.FindKey(i))) {
            for (const TopoDS_Shape& face : *found) {
                faces.push_back(faceMap.FindIndex(face) - 1);
            }
        }
        std::sort(faces.begin(), faces.end());
        faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    }
    return links;
}

void TopologyTracker::MatchEdgesByNeighbours(const TopoDS_Shape& result) const {
    const Links oldFaces = FacesOfEdges(original_);
    const Links newFaces = FacesOfEdges(result);
    const auto oldInfo = KernelAdapter::EnumerateEdges(WrapShape(original_));
    const auto newInfo = KernelAdapter::EnumerateEdges(WrapShape(result));
    std::vector<bool> taken(newFaces.size(), false);
    for (const auto& images : out_->edges) {
        for (const int index : images) {
            taken[static_cast<std::size_t>(index)] = true;
        }
    }

    const auto cameFrom = [&](const std::vector<int>& now, const std::vector<int>& before) {
        return now.size() == before.size() &&
               std::all_of(now.begin(), now.end(), [&](int face) {
                   return std::any_of(before.begin(), before.end(), [&](int old) {
                       const auto& images = out_->faces[static_cast<std::size_t>(old)];
                       return std::find(images.begin(), images.end(), face) != images.end();
                   });
               });
    };
    struct Candidate {
        double distance;
        std::size_t oldEdge;
        std::size_t newEdge;
    };
    std::vector<Candidate> candidates;
    for (std::size_t o = 0; o < oldFaces.size(); ++o) {
        if (!out_->edges[o].empty() || oldFaces[o].empty()) {
            continue;
        }
        for (std::size_t n = 0; n < newFaces.size(); ++n) {
            if (!taken[n] && cameFrom(newFaces[n], oldFaces[o])) {
                const double distance =
                    ToPoint(oldInfo[o].midpoint).Distance(ToPoint(newInfo[n].midpoint));
                candidates.push_back({distance, o, n});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.distance < b.distance;
    });
    for (const auto& c : candidates) {
        if (!taken[c.newEdge] && out_->edges[c.oldEdge].empty()) {
            taken[c.newEdge] = true;
            out_->edges[c.oldEdge].push_back(static_cast<int>(c.newEdge));
        }
    }
}

bool ShareCurves(const TopoDS_Shape& one, const TopoDS_Shape& other) {
    const auto curvesOf = [](const TopoDS_Shape& shape) {
        ShapeMap edges;
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        std::vector<const Geom_Curve*> curves;
        for (int i = 1; i <= edges.Extent(); ++i) {
            TopLoc_Location place;
            double first = 0.0;
            double last = 0.0;
            if (const auto curve = BRep_Tool::Curve(TopoDS::Edge(edges(i)), place, first, last); !curve.IsNull()) {
                curves.push_back(curve.get());
            }
        }
        std::sort(curves.begin(), curves.end());
        return curves;
    };
    const auto ofOne = curvesOf(one);
    const auto ofOther = curvesOf(other);
    return std::any_of(ofOne.begin(), ofOne.end(),
                       [&](const Geom_Curve* curve) { return std::binary_search(ofOther.begin(), ofOther.end(), curve); });
}

TopoDS_Shape WorkingCopy(const TopoDS_Shape& shape, TopologyTracker* tracker, bool withGeometry) {
    BRepBuilderAPI_Copy copy(shape, withGeometry);
    if (tracker != nullptr) {
        ShapeList arguments;
        arguments.Append(shape);
        tracker->Apply(arguments, copy);
    }
    return copy.Shape();
}

TopoDS_Shape UnifyFaces(const TopoDS_Shape& shape, TopologyTracker& tracker) {
    return UnifyFaces(shape, tracker, tracker.Dividers());
}

TopoDS_Shape UnifyFaces(const TopoDS_Shape& shape, TopologyTracker& tracker,
                        const NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher>& keep) {
    try {
        ShapeUpgrade_UnifySameDomain unify(shape, true, true, false);
        unify.KeepShapes(keep);
        unify.Build();
        const TopoDS_Shape unified = unify.Shape();
        if (!unified.IsNull() && BRepCheck_Analyzer(unified, true, HasFaces(unified, 30)).IsValid()) {
            tracker.Apply(*unify.History());
            return unified;
        }
    } catch (const Standard_Failure&) {
        // The shape before the merge is valid, only less tidy.
    }
    return shape;
}

} // namespace spark3d::kernel::detail
