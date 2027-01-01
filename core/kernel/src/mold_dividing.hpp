#pragma once

#include "occt_helpers.hpp"
#include "shape_impl.hpp"
#include "spark3d/kernel/mold_split.hpp"
#include "time_limit.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <Message_ProgressRange.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// Private to core/kernel: the steps that divide a mold along the outline of its part.
//
// Inside the solver everything happens in the "mold frame": the part is already scaled for shrinkage and turned so that the
// cavity opens towards +z.
namespace spark3d::kernel::mold {

inline constexpr double kLevel = 1.0e-4;  // A face normal this close to level counts as running along the pull
inline constexpr double kTimeLimit = 20.0; // Seconds. Far more than any ordinary part needs

inline const char* const kUndercut = "The part has an undercut: it cannot come out of the mold in this direction. "
                              "Check it with Draft Analysis";

inline const char* const kTooLong = "The mold took too long to work out. Simplify the part or try another pull direction";

inline const char* const kNoOutline = "A curved face could not be divided where it turns away from the pull direction. "
                               "Try another pull direction";

inline const char* const kNoHalves = "The mold block could not be divided into two halves along the parting line. "
                              "Try another pull direction, or let the other half form the straight walls";

/// Ends the work with a reason for the user. Caught in SplitMold, so it never leaves this file.
struct Stop {
    std::string reason;
};

[[noreturn]] inline void Fail(const char* reason) {
    throw Stop{reason};
}

using ShapeList = NCollection_List<TopoDS_Shape>;
using Ancestors = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;
using Clock = std::chrono::steady_clock;

class Budget {
public:
    Budget()
        : end_(Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(kTimeLimit))),
          watch_(new detail::TimeLimit(end_)) {}

    void Check() const {
        if (Clock::now() > end_) {
            Fail(kTooLong);
        }
    }
    Message_ProgressRange Range() { return watch_->Range(); }

private:
    Clock::time_point end_;
    occ::handle<detail::TimeLimit> watch_;
};

/// Builds a boolean operation that was set up by the caller. False when it failed.
template <typename Operation>
bool Run(Operation& operation, const ShapeList& objects, const ShapeList& tools, Budget& budget) {
    budget.Check();
    operation.SetArguments(objects);
    operation.SetTools(tools);
    operation.SetRunParallel(false); // The same result every time, and no surprise load on other cores
    operation.Build(budget.Range());
    budget.Check();
    return operation.IsDone() && !operation.HasErrors() && !operation.Shape().IsNull();
}

std::vector<TopoDS_Shape> SolidsOf(const TopoDS_Shape& shape);

struct Sample {
    gp_Pnt point;
    gp_Vec normal;       // Out of the part
    bool inside = false; // Clear of the border of the face
};

/// The normal of the surface as its parameters give it. False where it has none, as at the pole of a sphere.
bool NormalAt(const BRepAdaptor_Surface& surface, double u, double v, gp_Pnt& point, gp_Vec& normal);

/// Points spread over a face and along its border. The border points see a small or narrow face that
/// the grid misses, and the grid sees what happens in the middle of a large one.
std::vector<Sample> SampleFace(const TopoDS_Face& face);

/// The lowest and the highest z of the normals of a face.
struct Tilt {
    double low = 1.0;
    double high = -1.0;

    explicit Tilt(const std::vector<Sample>& samples) {
        for (const auto& sample : samples) {
            low = std::min(low, sample.normal.Z());
            high = std::max(high, sample.normal.Z());
        }
    }
    [[nodiscard]] bool Up(double limit = kLevel) const { return high > limit; }
    [[nodiscard]] bool Down(double limit = kLevel) const { return low < -limit; }
};

/// The edges along which a face that looks both up and down must be divided.
std::vector<TopoDS_Edge> SilhouetteEdges(const TopoDS_Face& face);

/// The solid with its faces divided along `edges`, which lie on them.
TopoDS_Solid DivideFaces(const TopoDS_Solid& solid, const std::vector<TopoDS_Edge>& edges, Budget& budget);

/// A straight cut across a flat wall.
struct WallCut {
    gp_Pnt from;
    gp_Pnt to;
};

/// True for an edge that one of the cuts left on its wall.
bool IsCutEdge(const TopoDS_Edge& edge, const std::vector<WallCut>& cuts, double tolerance);

/// Where flat walls must be divided so that the parting line can go straight on where a silhouette
/// ends on them: the flat end of a bar that lies on its side is cut at the height of the two lines
/// along the bar, and so each piece can go with the half of the round face beside it. Only walls on
/// whose border exactly two silhouettes end are cut. When the straight line between the two ends
/// runs through an opening of the wall, as where a bar stands out of the side of a block, the wall
/// is cut from both ends outwards instead.
std::vector<WallCut> WallCuts(const TopoDS_Solid& solid, const ShapeMap& faces, const std::vector<Tilt>& tilts,
                              const std::vector<TopoDS_Edge>& silhouettes, double size);

enum class Half { Cavity, Core };

struct PartFaces {
    ShapeMap faces;
    std::vector<std::vector<Sample>> samples; // By face, from 0
    std::vector<Half> half;
};

PartFaces AssignHalves(const TopoDS_Solid& solid, bool wallsToCore, double size, const std::vector<WallCut>& cuts);

struct Loop {
    std::vector<TopoDS_Edge> edges; // In order, each turned the way the loop runs
    std::vector<gp_Pnt> points;     // Closed: the last point is the first one again
    double zLow = 0.0;
    double zHigh = 0.0;
    double xLow = 0.0;
    double xHigh = 0.0;
    double yLow = 0.0;
    double yHigh = 0.0;

    [[nodiscard]] double Footprint() const { return (xHigh - xLow) * (yHigh - yLow); }
};

/// The closed loops of edges between cavity faces and core faces. The outer one comes first.
std::vector<Loop> PartingLoops(const TopoDS_Solid& solid, const PartFaces& part, double size);

TopoDS_Wire WireOf(const Loop& loop);

struct Block {
    double xLow = 0.0;
    double xHigh = 0.0;
    double yLow = 0.0;
    double yHigh = 0.0;
    double zLow = 0.0;
    double zHigh = 0.0;

    [[nodiscard]] double Size() const { return std::hypot(xHigh - xLow, yHigh - yLow, zHigh - zLow); }
};

/// The flat face around a flat loop, out to beyond the block. Null when no plane fits the loop.
TopoDS_Face FlatSurround(const Loop& loop, const Block& block);

/// Faces that fan out from a loop that is not flat: every edge is joined to a copy of itself that is
/// made larger around the middle of the loop while keeping its height.
std::vector<TopoDS_Shape> FanSurround(const Loop& loop, const Block& block);

/// The face that closes a hole through the part.
TopoDS_Face ShutOff(const Loop& loop);

/// One solid out of pieces that touch each other.
TopoDS_Shape Join(const std::vector<TopoDS_Shape>& pieces, Budget& budget);

} // namespace spark3d::kernel::mold
