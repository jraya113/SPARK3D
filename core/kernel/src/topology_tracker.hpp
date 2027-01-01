#pragma once

#include "kernel_helpers.hpp"

#include <BRepTools_History.hxx>
#include <NCollection_Map.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <vector>

// Private to core/kernel: following the faces and edges of a shape through an operation.
namespace spark3d::kernel::detail {

/// Follows the faces and edges of one shape through the steps of an operation, using the
/// history that each OCCT algorithm records. Does nothing if no history was asked for.
class TopologyTracker {
public:
    TopologyTracker(const TopoDS_Shape& original, TopologyHistory* out);

    void Apply(const BRepTools_History& step);

    template <typename Algo>
    void Apply(const ShapeList& arguments, Algo& algo) {
        if (out_ != nullptr) {
            Apply(BRepTools_History(arguments, algo));
        }
    }

    /// Says what a face becomes, for steps that rebuild it as part of another shape.
    void SetFace(int index, const TopoDS_Shape& image);

    /// Writes the history if the operation succeeded, and passes its result on.
    Result<Shape> Finish(Result<Shape> result) const;

    /// What became of the edges that divided one flat or round face of the original in two.
    [[nodiscard]] NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> Dividers() const;

private:
    using Images = std::vector<ShapeList>;
    using Links = std::vector<std::vector<int>>;

    void Start(TopAbs_ShapeEnum type, Images& images) const;

    static Links Indices(const TopoDS_Shape& result, TopAbs_ShapeEnum type, const Images& images);

    /// Sorted indices of the faces next to each edge of `shape`.
    static Links FacesOfEdges(const TopoDS_Shape& shape);

    /// Fillets, chamfers and rebuilt faces come with a history for faces but not for all edges.
    /// An edge between two faces is still the same edge if it lies between what those became.
    void MatchEdgesByNeighbours(const TopoDS_Shape& result) const;

    TopoDS_Shape original_;
    TopologyHistory* out_;
    Images faces_;
    Images edges_;
};

/// Copies topology but shares surfaces and curves. OCCT builders add curves and tolerances to
/// the shapes they are given, and those shapes may be shared with the document's undo steps.
/// `withGeometry` copies surfaces and curves too.
TopoDS_Shape WorkingCopy(const TopoDS_Shape& shape, TopologyTracker* tracker = nullptr, bool withGeometry = false);

/// Whether an edge of one shape runs on the same curve in memory as one of the other, as in two pieces of one body.
bool ShareCurves(const TopoDS_Shape& one, const TopoDS_Shape& other);

/// Runs one boolean without modifying `object` or `tool`. Returns a null shape on failure. Shapes closer than `nearly` count as
/// touching.
template <typename BooleanAlgo>
TopoDS_Shape RunBoolean(
    const TopoDS_Shape& object, const TopoDS_Shape& tool, TopologyTracker* tracker = nullptr, double nearly = 0.0) {
    ShapeList objects;
    // The library joins copies wrongly when they still share a curve.
    objects.Append(WorkingCopy(object, tracker, ShareCurves(object, tool)));
    ShapeList tools;
    tools.Append(WorkingCopy(tool, tracker));
    BooleanAlgo algo;
    algo.SetArguments(objects);
    algo.SetTools(tools);
    algo.SetFuzzyValue(nearly);
    // The order of the faces and edges stays the same, see KernelTest.CutsGiveTheSameResultEveryTime.
    algo.SetRunParallel(HasFaces(object, 250) || HasFaces(tool, 250));
    algo.Build();
    if (!algo.IsDone()) {
        return TopoDS_Shape();
    }
    if (tracker != nullptr) {
        ShapeList arguments = objects;
        arguments.Append(tools.First());
        tracker->Apply(arguments, algo);
    }
    return algo.Shape();
}

/// Merges coplanar and co-cylindrical neighbours, but not those that were already divided in the
/// original. Keeps `shape` if the merge fails.
TopoDS_Shape UnifyFaces(const TopoDS_Shape& shape, TopologyTracker& tracker);

/// The same, but only the edges in `keep` stay between faces that could be one.
TopoDS_Shape UnifyFaces(const TopoDS_Shape& shape, TopologyTracker& tracker,
                        const NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher>& keep);

} // namespace spark3d::kernel::detail
