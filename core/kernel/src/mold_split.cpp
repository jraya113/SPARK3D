#include "spark3d/kernel/mold_split.hpp"

#include "occt_helpers.hpp"
#include "shape_impl.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_GTransform.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFill.hxx>
#include <BRepFill_Filling.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAbs_Shape.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Surface.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressRange.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopAbs_State.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_GTrsf.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <gp_XY.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::kernel {

namespace {

// Inside the solver everything happens in the "mold frame": the part is already scaled for
// shrinkage and turned so that the cavity opens towards +z.

constexpr double kLevel = 1.0e-4;  // A face normal this close to level counts as running along the pull
constexpr double kSlack = 5.0e-3;  // What a face may still look the wrong way after it was divided
constexpr int kSampleGrid = 10;    // Sample points per direction on a face
constexpr int kOutlineGrid = 48;   // Cells per direction when a silhouette is traced
constexpr double kTimeLimit = 20.0; // Seconds. Far more than any ordinary part needs

const char* const kUndercut = "The part has an undercut: it cannot come out of the mold in this direction. "
                              "Check it with Draft Analysis";
const char* const kTooLong = "The mold took too long to work out. Simplify the part or try another pull direction";
const char* const kNoOutline = "A curved face could not be divided where it turns away from the pull direction. "
                               "Try another pull direction";
const char* const kBrokenLine = "The parting line cannot be followed around the part: it forks or stops. "
                                "Try another pull direction, or let the other half form the straight walls";
const char* const kWindingLine = "The parting line goes up and down and winds too much for an automatic parting "
                                 "surface. Try another pull direction, or let the other half form the straight walls";
const char* const kNoHalves = "The mold block could not be divided into two halves along the parting line. "
                              "Try another pull direction, or let the other half form the straight walls";
const char* const kBadHalves = "The mold halves came out damaged. Try another pull direction or other margins";

/// Ends the work with a reason for the user. Caught in SplitMold, so it never leaves this file.
struct Stop {
    std::string reason;
};

[[noreturn]] void Fail(const char* reason) {
    throw Stop{reason};
}

using ShapeList = NCollection_List<TopoDS_Shape>;
using Ancestors = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;
using Clock = std::chrono::steady_clock;

/// Lets a long boolean operation give up instead of hanging.
class Watch : public Message_ProgressIndicator {
public:
    explicit Watch(Clock::time_point end) : end_(end) {}
    bool UserBreak() override { return Clock::now() > end_; }
    void Show(const Message_ProgressScope&, const bool) override {}

private:
    Clock::time_point end_;
};

class Budget {
public:
    Budget()
        : end_(Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(kTimeLimit))),
          watch_(new Watch(end_)) {}

    void Check() const {
        if (Clock::now() > end_) {
            Fail(kTooLong);
        }
    }
    Message_ProgressRange Range() { return watch_->Start(); }

private:
    Clock::time_point end_;
    occ::handle<Watch> watch_;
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

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props, 1.0e-7); // The plain call is too coarse for twisted faces
    return props.Mass();
}

std::vector<TopoDS_Shape> SolidsOf(const TopoDS_Shape& shape) {
    std::vector<TopoDS_Shape> solids;
    const ShapeMap map = SubShapes(shape, TopAbs_SOLID);
    for (int i = 1; i <= map.Extent(); ++i) {
        solids.push_back(map.FindKey(i));
    }
    return solids;
}

// --- Which way the faces look --------------------------------------------------------------------

struct Sample {
    gp_Pnt point;
    gp_Vec normal;       // Out of the part
    bool inside = false; // Clear of the border of the face
};

/// The normal of the surface as its parameters give it. False where it has none, as at the pole of a sphere.
bool NormalAt(const BRepAdaptor_Surface& surface, double u, double v, gp_Pnt& point, gp_Vec& normal) {
    gp_Vec du;
    gp_Vec dv;
    surface.D1(u, v, point, du, dv);
    normal = du.Crossed(dv);
    const double size = normal.Magnitude();
    if (!(size > 1.0e-9 * du.Magnitude() * dv.Magnitude())) {
        return false;
    }
    normal /= size;
    return true;
}

/// Points spread over a face and along its border. The border points see a small or narrow face that
/// the grid misses, and the grid sees what happens in the middle of a large one.
std::vector<Sample> SampleFace(const TopoDS_Face& face) {
    std::vector<Sample> samples;
    const BRepAdaptor_Surface surface(face);
    const double flip = face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0;
    const auto add = [&](double u, double v, bool inside) {
        Sample sample;
        if (NormalAt(surface, u, v, sample.point, sample.normal)) {
            sample.normal *= flip;
            sample.inside = inside;
            samples.push_back(sample);
        }
    };

    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    BRepTopAdaptor_FClass2d within(face, 1.0e-9);
    for (int i = 0; i < kSampleGrid; ++i) {
        for (int j = 0; j < kSampleGrid; ++j) {
            const double u = u0 + (i + 0.5) / kSampleGrid * (u1 - u0);
            const double v = v0 + (j + 0.5) / kSampleGrid * (v1 - v0);
            if (within.Perform(gp_Pnt2d(u, v)) == TopAbs_IN) {
                add(u, v, true);
            }
        }
    }
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        double first = 0.0;
        double last = 0.0;
        const occ::handle<Geom2d_Curve> curve =
            BRep_Tool::CurveOnSurface(TopoDS::Edge(it.Current()), face, first, last);
        if (curve.IsNull()) {
            continue;
        }
        for (int k = 0; k < 5; ++k) {
            const gp_Pnt2d uv = curve->Value(first + (k + 0.5) / 5.0 * (last - first));
            add(uv.X(), uv.Y(), false);
        }
    }
    return samples;
}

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

// --- Silhouettes ---------------------------------------------------------------------------------

struct Trace {
    std::vector<gp_Pnt2d> points; // In the parameters of the surface
    bool closed = false;
};

/// The z of the normal of the surface. At a pole the surface has no normal: there the one a hair
/// inside the parameter rectangle stands in for it.
double Level(const BRepAdaptor_Surface& surface, double u0, double u1, double v0, double v1, double u, double v) {
    gp_Pnt point;
    gp_Vec normal;
    if (NormalAt(surface, u, v, point, normal)) {
        return normal.Z();
    }
    u = std::clamp(u, u0 + 1.0e-7 * (u1 - u0), u1 - 1.0e-7 * (u1 - u0));
    v = std::clamp(v, v0 + 1.0e-7 * (v1 - v0), v1 - 1.0e-7 * (v1 - v0));
    return NormalAt(surface, u, v, point, normal) ? normal.Z() : 0.0;
}

/// Traces where the normal of the surface is level, over the whole parameter rectangle of the face.
/// Works on a grid: every crossing of a grid line is refined until it is exact, so for a cylinder,
/// a cone and an upright sphere or torus the points lie exactly on one straight parameter line.
std::vector<Trace> TraceLevelNormal(const BRepAdaptor_Surface& surface, double u0, double u1, double v0, double v1) {
    const int n = kOutlineGrid;
    const double du = (u1 - u0) / n;
    const double dv = (v1 - v0) / n;
    const auto level = [&](double u, double v) { return Level(surface, u0, u1, v0, v1, u, v); };
    std::vector<char> above(static_cast<std::size_t>((n + 1) * (n + 1)));
    const auto node = [&](int i, int j) -> char& { return above[static_cast<std::size_t>(j * (n + 1) + i)]; };
    for (int j = 0; j <= n; ++j) {
        for (int i = 0; i <= n; ++i) {
            node(i, j) = level(u0 + i * du, v0 + j * dv) >= 0.0 ? 1 : 0;
        }
    }

    // A crossing sits on the grid line that leaves node (i, j) to the right or upwards.
    std::map<int, gp_Pnt2d> crossings;
    const auto crossing = [&](bool right, int i, int j) {
        const int id = (right ? 0 : (n + 1) * (n + 1)) + j * (n + 1) + i;
        if (crossings.find(id) == crossings.end()) {
            gp_Pnt2d a(u0 + i * du, v0 + j * dv);
            gp_Pnt2d b = right ? gp_Pnt2d(a.X() + du, a.Y()) : gp_Pnt2d(a.X(), a.Y() + dv);
            const bool aboveAtA = node(i, j) != 0;
            for (int step = 0; step < 52; ++step) {
                const gp_Pnt2d middle(0.5 * (a.X() + b.X()), 0.5 * (a.Y() + b.Y()));
                ((level(middle.X(), middle.Y()) >= 0.0) == aboveAtA ? a : b) = middle;
            }
            crossings[id] = gp_Pnt2d(0.5 * (a.X() + b.X()), 0.5 * (a.Y() + b.Y()));
        }
        return id;
    };

    std::map<int, std::vector<int>> links;
    const auto link = [&](int a, int b) {
        links[a].push_back(b);
        links[b].push_back(a);
    };
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const bool a = node(i, j) != 0;
            const bool b = node(i + 1, j) != 0;
            const bool c = node(i + 1, j + 1) != 0;
            const bool d = node(i, j + 1) != 0;
            const int count = (a != b ? 1 : 0) + (b != c ? 1 : 0) + (c != d ? 1 : 0) + (d != a ? 1 : 0);
            if (count == 0) {
                continue;
            }
            if (count == 4) {
                // Two lines pass through the cell. The middle tells which corners they cut off.
                const bool middle = level(u0 + (i + 0.5) * du, v0 + (j + 0.5) * dv) >= 0.0;
                if (middle == a) {
                    link(crossing(true, i, j), crossing(false, i + 1, j));
                    link(crossing(true, i, j + 1), crossing(false, i, j));
                } else {
                    link(crossing(false, i, j), crossing(true, i, j));
                    link(crossing(false, i + 1, j), crossing(true, i, j + 1));
                }
                continue;
            }
            std::vector<int> ends;
            if (a != b) {
                ends.push_back(crossing(true, i, j));
            }
            if (b != c) {
                ends.push_back(crossing(false, i + 1, j));
            }
            if (c != d) {
                ends.push_back(crossing(true, i, j + 1));
            }
            if (d != a) {
                ends.push_back(crossing(false, i, j));
            }
            link(ends[0], ends[1]);
        }
    }

    // Every crossing has one or two neighbors, so the links form plain chains and rings.
    std::vector<Trace> traces;
    std::map<int, bool> used;
    const auto walk = [&](int start) {
        Trace trace;
        int current = start;
        while (true) {
            used[current] = true;
            trace.points.push_back(crossings[current]);
            int next = -1;
            for (const int candidate : links[current]) {
                if (!used[candidate]) {
                    next = candidate;
                    break;
                }
            }
            if (next < 0) {
                break;
            }
            current = next;
        }
        const auto& last = links[current];
        trace.closed = trace.points.size() > 2 && std::find(last.begin(), last.end(), start) != last.end();
        traces.push_back(std::move(trace));
    };
    for (const auto& [id, neighbors] : links) {
        if (neighbors.size() == 1 && !used[id]) {
            walk(id);
        }
    }
    for (const auto& [id, neighbors] : links) {
        if (!used[id]) {
            walk(id);
        }
    }
    return traces;
}

/// Puts an exact point of the silhouette between every two points of a trace, which makes the curve
/// through them sixteen times as accurate.
void Densify(std::vector<gp_Pnt2d>& points, const BRepAdaptor_Surface& surface, double u0, double u1, double v0,
             double v1) {
    std::vector<gp_Pnt2d> dense;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        dense.push_back(points[i]);
        // Search across the trace, half as far to each side as the two points lie apart.
        const gp_XY across(0.5 * (points[i].Y() - points[i + 1].Y()), 0.5 * (points[i + 1].X() - points[i].X()));
        const gp_XY middle = 0.5 * (points[i].XY() + points[i + 1].XY());
        gp_XY a = middle - across;
        gp_XY b = middle + across;
        if (std::min(a.X(), b.X()) < u0 || std::max(a.X(), b.X()) > u1 || std::min(a.Y(), b.Y()) < v0 ||
            std::max(a.Y(), b.Y()) > v1) {
            continue;
        }
        const bool aboveAtA = Level(surface, u0, u1, v0, v1, a.X(), a.Y()) >= 0.0;
        if ((Level(surface, u0, u1, v0, v1, b.X(), b.Y()) >= 0.0) == aboveAtA) {
            continue;
        }
        for (int step = 0; step < 52; ++step) {
            const gp_XY half = 0.5 * (a + b);
            ((Level(surface, u0, u1, v0, v1, half.X(), half.Y()) >= 0.0) == aboveAtA ? a : b) = half;
        }
        dense.emplace_back(0.5 * (a + b));
    }
    dense.push_back(points.back());
    points = std::move(dense);
}

/// An edge on the surface through the points of a trace. Null when none can be made.
TopoDS_Edge EdgeOnSurface(const BRepAdaptor_Surface& adaptor, const occ::handle<Geom_Surface>& surface,
                          const std::vector<gp_Pnt2d>& points, bool closed, double u0, double u1, double v0,
                          double v1) {
    const double cellU = (u1 - u0) / kOutlineGrid;
    const double cellV = (v1 - v0) / kOutlineGrid;
    // Two crossings next to a grid node can nearly coincide, which would make the curve wiggle.
    std::vector<gp_Pnt2d> kept;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const bool last = i + 1 == points.size();
        if (!kept.empty() && std::hypot((points[i].X() - kept.back().X()) / cellU,
                                        (points[i].Y() - kept.back().Y()) / cellV) < 0.05) {
            if (last && kept.size() > 1) {
                kept.back() = points[i];
            }
            continue;
        }
        kept.push_back(points[i]);
    }
    if (kept.size() < 2) {
        return {};
    }
    const auto [uLow, uHigh] = std::minmax_element(kept.begin(), kept.end(), [](const gp_Pnt2d& a, const gp_Pnt2d& b) {
        return a.X() < b.X();
    });
    const auto [vLow, vHigh] = std::minmax_element(kept.begin(), kept.end(), [](const gp_Pnt2d& a, const gp_Pnt2d& b) {
        return a.Y() < b.Y();
    });
    const double spreadU = uHigh->X() - uLow->X();
    const double spreadV = vHigh->Y() - vLow->Y();

    // Along one parameter line the silhouette is the exact line or circle of the surface.
    if (!closed && spreadU <= 1.0e-9 * cellU && spreadV > 1.0e-9 * cellV) {
        BRepBuilderAPI_MakeEdge edge(surface->UIso(0.5 * (uLow->X() + uHigh->X())), vLow->Y(), vHigh->Y());
        return edge.IsDone() ? edge.Edge() : TopoDS_Edge();
    }
    if (!closed && spreadV <= 1.0e-9 * cellV && spreadU > 1.0e-9 * cellU) {
        BRepBuilderAPI_MakeEdge edge(surface->VIso(0.5 * (vLow->Y() + vHigh->Y())), uLow->X(), uHigh->X());
        return edge.IsDone() ? edge.Edge() : TopoDS_Edge();
    }
    if (closed && kept.size() < 3) {
        return {};
    }
    if (closed) {
        kept.push_back(kept.front());
    }
    Densify(kept, adaptor, u0, u1, v0, v1);
    Densify(kept, adaptor, u0, u1, v0, v1);
    if (closed) {
        kept.pop_back();
    }
    occ::handle<NCollection_HArray1<gp_Pnt2d>> array =
        new NCollection_HArray1<gp_Pnt2d>(1, static_cast<int>(kept.size()));
    for (std::size_t i = 0; i < kept.size(); ++i) {
        array->SetValue(static_cast<int>(i) + 1, kept[i]);
    }
    Geom2dAPI_Interpolate interpolate(array, closed, 1.0e-12);
    interpolate.Perform();
    if (!interpolate.IsDone()) {
        return {};
    }
    BRepBuilderAPI_MakeEdge edge(occ::handle<Geom2d_Curve>(interpolate.Curve()), surface);
    if (!edge.IsDone()) {
        return {};
    }
    TopoDS_Edge result = edge.Edge();
    return BRepLib::BuildCurves3d(result, 1.0e-7) ? result : TopoDS_Edge();
}

/// The edges along which a face that looks both up and down must be divided.
std::vector<TopoDS_Edge> SilhouetteEdges(const TopoDS_Face& face) {
    std::vector<TopoDS_Edge> edges;
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    if (!(u1 > u0) || !(v1 > v0) || !std::isfinite(u1 - u0) || !std::isfinite(v1 - v0)) {
        return edges;
    }
    const BRepAdaptor_Surface adaptor(face);
    const occ::handle<Geom_Surface> surface = BRep_Tool::Surface(face);
    BRepTopAdaptor_FClass2d within(face, 1.0e-9);

    for (Trace& trace : TraceLevelNormal(adaptor, u0, u1, v0, v1)) {
        std::vector<char> inside;
        bool all = true;
        for (const gp_Pnt2d& point : trace.points) {
            inside.push_back(within.Perform(point) != TopAbs_OUT ? 1 : 0);
            all = all && inside.back() != 0;
        }
        if (all) {
            const TopoDS_Edge edge = EdgeOnSurface(adaptor, surface, trace.points, trace.closed, u0, u1, v0, v1);
            if (!edge.IsNull()) {
                edges.push_back(edge);
            }
            continue;
        }
        if (trace.closed) {
            // Start a ring outside the face, so that it can be handled as a chain.
            const auto outside = std::find(inside.begin(), inside.end(), char(0)) - inside.begin();
            std::rotate(trace.points.begin(), trace.points.begin() + outside, trace.points.end());
            std::rotate(inside.begin(), inside.begin() + outside, inside.end());
            trace.points.push_back(trace.points.front());
            inside.push_back(0);
        }
        // Keep what runs over the face, with one point more at each end to reach across its border.
        const std::size_t count = trace.points.size();
        for (std::size_t i = 0; i < count; ++i) {
            if (inside[i] == 0) {
                continue;
            }
            std::size_t end = i;
            while (end + 1 < count && inside[end + 1] != 0) {
                ++end;
            }
            const std::size_t from = i > 0 ? i - 1 : 0;
            const std::size_t to = std::min(end + 1, count - 1);
            const std::vector<gp_Pnt2d> part(trace.points.begin() + static_cast<std::ptrdiff_t>(from),
                                             trace.points.begin() + static_cast<std::ptrdiff_t>(to) + 1);
            if (TopoDS_Edge edge = EdgeOnSurface(adaptor, surface, part, false, u0, u1, v0, v1); !edge.IsNull()) {
                edges.push_back(edge);
            }
            i = end;
        }
    }
    return edges;
}

/// The solid with its faces divided along `edges`, which lie on them.
TopoDS_Solid DivideFaces(const TopoDS_Solid& solid, const std::vector<TopoDS_Edge>& edges, Budget& budget) {
    ShapeList objects;
    ShapeList tools;
    objects.Append(solid);
    for (const auto& edge : edges) {
        tools.Append(edge);
    }
    BRepAlgoAPI_Splitter splitter;
    if (!Run(splitter, objects, tools, budget)) {
        Fail(kNoOutline);
    }
    const auto solids = SolidsOf(splitter.Shape());
    if (solids.size() != 1) {
        Fail(kNoOutline);
    }
    return TopoDS::Solid(solids.front());
}

// --- Cavity or core ------------------------------------------------------------------------------

enum class Look { Up, Down, Wall };
enum class Half { Cavity, Core };

struct PartFaces {
    ShapeMap faces;
    std::vector<std::vector<Sample>> samples; // By face, from 0
    std::vector<Half> half;
};

/// True when something of the part lies in the way of a face that moves up or down.
bool Blocked(IntCurvesFace_ShapeIntersector& ray, const std::vector<Sample>& samples, bool upwards, double size) {
    int inside = 0;
    for (const Sample& sample : samples) {
        // A ray from a border can graze the neighboring face. A quarter of the others is enough here.
        if (!sample.inside || inside++ % 4 != 0) {
            continue;
        }
        // Starts just off the face, so that the face itself does not count.
        const gp_Pnt start = sample.point.Translated(sample.normal * (1.0e-4 * size));
        ray.Perform(gp_Lin(start, upwards ? gp::DZ() : gp_Dir(0.0, 0.0, -1.0)), 0.0, 4.0 * size);
        if (ray.IsDone() && ray.NbPnt() > 0) {
            return true;
        }
    }
    return false;
}

PartFaces AssignHalves(const TopoDS_Solid& solid, bool wallsToCore, double size) {
    PartFaces part;
    part.faces = SubShapes(solid, TopAbs_FACE);
    const int count = part.faces.Extent();
    std::vector<Look> look(static_cast<std::size_t>(count), Look::Wall);
    for (int i = 0; i < count; ++i) {
        part.samples.push_back(SampleFace(TopoDS::Face(part.faces.FindKey(i + 1))));
        const Tilt tilt(part.samples.back());
        if (tilt.Up(kSlack) && tilt.Down(kSlack)) {
            Fail(kNoOutline);
        }
        if (tilt.Up() || tilt.Down()) {
            look[static_cast<std::size_t>(i)] = tilt.high > -tilt.low ? Look::Up : Look::Down;
        }
    }

    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    std::vector<std::vector<int>> neighbors(static_cast<std::size_t>(count));
    for (int e = 1; e <= owners.Extent(); ++e) {
        std::vector<int> around;
        for (const TopoDS_Shape& face : owners.FindFromIndex(e)) {
            around.push_back(part.faces.FindIndex(face) - 1);
        }
        for (const int a : around) {
            for (const int b : around) {
                if (a != b) {
                    neighbors[static_cast<std::size_t>(a)].push_back(b);
                }
            }
        }
    }

    IntCurvesFace_ShapeIntersector ray;
    ray.Load(solid, 1.0e-7);
    part.half.assign(static_cast<std::size_t>(count), Half::Cavity);
    std::vector<char> seen(static_cast<std::size_t>(count), 0);
    for (int i = 0; i < count; ++i) {
        const auto at = static_cast<std::size_t>(i);
        if (look[at] != Look::Wall) {
            part.half[at] = look[at] == Look::Up ? Half::Cavity : Half::Core;
            continue;
        }
        if (seen[at] != 0) {
            continue;
        }
        // Walls that hang together come out of the same half, whichever faces they end at.
        std::vector<int> group{i};
        seen[at] = 1;
        bool up = false;
        bool down = false;
        for (std::size_t next = 0; next < group.size(); ++next) {
            for (const int other : neighbors[static_cast<std::size_t>(group[next])]) {
                const auto o = static_cast<std::size_t>(other);
                up = up || look[o] == Look::Up;
                down = down || look[o] == Look::Down;
                if (look[o] == Look::Wall && seen[o] == 0) {
                    seen[o] = 1;
                    group.push_back(other);
                }
            }
        }
        const bool free = up == down; // The group can go either way
        const Half half = free ? (wallsToCore ? Half::Core : Half::Cavity) : (up ? Half::Cavity : Half::Core);
        for (const int member : group) {
            const auto m = static_cast<std::size_t>(member);
            part.half[m] = half;
            // Except a wall that is caught in that half and free in the other, like the riser of a
            // step in the underside: it makes a step in the parting line instead of an undercut.
            if (free && Blocked(ray, part.samples[m], half == Half::Cavity, size) &&
                !Blocked(ray, part.samples[m], half != Half::Cavity, size)) {
                part.half[m] = half == Half::Cavity ? Half::Core : Half::Cavity;
            }
        }
    }
    for (std::size_t i = 0; i < part.half.size(); ++i) {
        if (Blocked(ray, part.samples[i], part.half[i] == Half::Cavity, size)) {
            Fail(kUndercut);
        }
    }
    return part;
}

// --- Parting line --------------------------------------------------------------------------------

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

std::vector<gp_Pnt> PointsAlong(const TopoDS_Edge& edge, double size) {
    std::vector<gp_Pnt> points;
    const BRepAdaptor_Curve curve(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)));
    const GCPnts_TangentialDeflection spread(curve, 0.15, 2.0e-3 * size, 2);
    for (int i = 1; i <= spread.NbPoints(); ++i) {
        points.push_back(spread.Value(i));
    }
    if (edge.Orientation() == TopAbs_REVERSED) {
        std::reverse(points.begin(), points.end());
    }
    return points;
}

void Measure(Loop& loop, double size) {
    for (const TopoDS_Edge& edge : loop.edges) {
        const auto points = PointsAlong(edge, size);
        loop.points.insert(loop.points.end(), points.begin() + (loop.points.empty() ? 0 : 1), points.end());
    }
    if (loop.points.empty()) {
        Fail(kBrokenLine);
    }
    loop.points.back() = loop.points.front();
    loop.xLow = loop.xHigh = loop.points.front().X();
    loop.yLow = loop.yHigh = loop.points.front().Y();
    loop.zLow = loop.zHigh = loop.points.front().Z();
    for (const gp_Pnt& p : loop.points) {
        loop.xLow = std::min(loop.xLow, p.X());
        loop.xHigh = std::max(loop.xHigh, p.X());
        loop.yLow = std::min(loop.yLow, p.Y());
        loop.yHigh = std::max(loop.yHigh, p.Y());
        loop.zLow = std::min(loop.zLow, p.Z());
        loop.zHigh = std::max(loop.zHigh, p.Z());
    }
}

/// The closed loops of edges between cavity faces and core faces. The outer one comes first.
std::vector<Loop> PartingLoops(const TopoDS_Solid& solid, const PartFaces& part, double size) {
    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    std::vector<TopoDS_Edge> edges;
    for (int e = 1; e <= owners.Extent(); ++e) {
        const TopoDS_Edge edge = TopoDS::Edge(owners.FindKey(e).Oriented(TopAbs_FORWARD));
        bool cavity = false;
        bool core = false;
        for (const TopoDS_Shape& face : owners.FindFromIndex(e)) {
            const Half half = part.half[static_cast<std::size_t>(part.faces.FindIndex(face) - 1)];
            cavity = cavity || half == Half::Cavity;
            core = core || half == Half::Core;
        }
        if (cavity && core && !BRep_Tool::Degenerated(edge)) {
            edges.push_back(edge);
        }
    }

    ShapeMap corners;
    std::vector<std::pair<int, int>> ends; // The corners of every edge, from 1
    std::map<int, std::vector<std::size_t>> meeting;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        TopoDS_Vertex first;
        TopoDS_Vertex last;
        TopExp::Vertices(edges[i], first, last);
        if (first.IsNull() || last.IsNull()) {
            Fail(kBrokenLine);
        }
        ends.emplace_back(corners.Add(first), corners.Add(last));
        meeting[ends.back().first].push_back(i);
        meeting[ends.back().second].push_back(i);
    }
    for (const auto& [corner, edgesThere] : meeting) {
        if (edgesThere.size() != 2) {
            Fail(kBrokenLine);
        }
    }

    std::vector<Loop> loops;
    std::vector<char> used(edges.size(), 0);
    for (std::size_t start = 0; start < edges.size(); ++start) {
        if (used[start] != 0) {
            continue;
        }
        Loop loop;
        std::size_t current = start;
        int corner = ends[start].first;
        while (used[current] == 0) {
            used[current] = 1;
            const bool forward = ends[current].first == corner;
            loop.edges.push_back(forward ? edges[current] : TopoDS::Edge(edges[current].Reversed()));
            corner = forward ? ends[current].second : ends[current].first;
            const auto& there = meeting[corner];
            current = there[0] == current ? there[1] : there[0];
        }
        if (corner != ends[start].first) {
            Fail(kBrokenLine);
        }
        Measure(loop, size);
        loops.push_back(std::move(loop));
    }
    if (loops.empty()) {
        Fail("No parting line was found around the part. Try another pull direction");
    }
    const auto outer = std::max_element(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
        return a.Footprint() < b.Footprint();
    });
    std::iter_swap(loops.begin(), outer);
    return loops;
}

TopoDS_Wire WireOf(const Loop& loop) {
    BRepBuilderAPI_MakeWire wire;
    for (const TopoDS_Edge& edge : loop.edges) {
        wire.Add(edge);
    }
    if (!wire.IsDone()) {
        Fail(kBrokenLine);
    }
    return wire.Wire();
}

// --- Parting surface -----------------------------------------------------------------------------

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
TopoDS_Face FlatSurround(const Loop& loop, const Block& block) {
    // The plane is fitted to the loop: a traced silhouette is level only within its own accuracy.
    BRepBuilderAPI_MakeFace island(WireOf(loop), true);
    if (!island.IsDone()) {
        return {}; // Not level enough for a plane
    }
    const BRepAdaptor_Surface fitted(island.Face(), false);
    if (fitted.GetType() != GeomAbs_Plane) {
        return {};
    }
    const gp_Pln plane = fitted.Plane();
    const gp_Dir normal = plane.Axis().Direction();
    const gp_Pnt origin = plane.Location();
    if (std::abs(normal.Z()) < 0.9) {
        Fail(kNoHalves);
    }
    const double beyond = 0.05 * block.Size();
    BRepBuilderAPI_MakePolygon border;
    const double xs[] = {block.xLow - beyond, block.xHigh + beyond, block.xHigh + beyond, block.xLow - beyond};
    const double ys[] = {block.yLow - beyond, block.yLow - beyond, block.yHigh + beyond, block.yHigh + beyond};
    for (int i = 0; i < 4; ++i) {
        const double offset = normal.X() * (xs[i] - origin.X()) + normal.Y() * (ys[i] - origin.Y());
        border.Add(gp_Pnt(xs[i], ys[i], origin.Z() - offset / normal.Z()));
    }
    border.Close();
    BRepBuilderAPI_MakeFace sheet(plane, border.Wire(), true);
    if (!sheet.IsDone()) {
        Fail(kNoHalves);
    }
    // Which way around the hole must run depends on how the two faces came out, so try both.
    const TopoDS_Wire rim = BRepTools::OuterWire(island.Face());
    for (const bool reversed : {true, false}) {
        BRepBuilderAPI_MakeFace surround(sheet.Face());
        surround.Add(reversed ? TopoDS::Wire(rim.Reversed()) : rim);
        if (surround.IsDone() && BRepCheck_Analyzer(surround.Face()).IsValid()) {
            return surround.Face();
        }
    }
    Fail(kNoHalves);
}

/// How far `center` stays from the outline, seen along the pull. Negative when the outline does not
/// run around it in one sweep, which a surface that fans out from there needs.
double Clearance(const std::vector<gp_XY>& outline, const gp_XY& center, double size) {
    double nearest = size;
    double turn = 0.0;
    int sign = 0;
    for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
        const gp_XY a = outline[i] - center;
        const gp_XY b = outline[i + 1] - center;
        const gp_XY step = b - a;
        const double length = step.Modulus();
        if (length < 1.0e-9 * size) {
            continue; // An edge straight along the pull
        }
        const double cross = a.Crossed(b);
        // An edge that points at the center would give a surface without width.
        if (std::abs(cross) < 1.0e-3 * size * length || (sign != 0 && (cross > 0.0) != (sign > 0))) {
            return -1.0;
        }
        sign = cross > 0.0 ? 1 : -1;
        turn += std::atan2(cross, a.Dot(b));
        const double along = std::clamp(-a.Dot(step) / (length * length), 0.0, 1.0);
        nearest = std::min(nearest, (a + step * along).Modulus());
    }
    return std::abs(turn) < 2.0 * std::numbers::pi + 0.1 ? nearest : -1.0;
}

/// The face between an edge of the parting line and its copy far outside.
TopoDS_Face FanFace(const TopoDS_Edge& edge, const TopoDS_Edge& far) {
    TopoDS_Vertex a1;
    TopoDS_Vertex a2;
    TopoDS_Vertex b1;
    TopoDS_Vertex b2;
    TopExp::Vertices(edge, a1, a2);
    TopExp::Vertices(far, b1, b2);
    // Flat wherever possible: flat faces cut faster and more reliably than curved ones.
    BRepBuilderAPI_MakeEdge out(a2, b2);
    BRepBuilderAPI_MakeEdge back(b1, a1);
    if (out.IsDone() && back.IsDone()) {
        BRepBuilderAPI_MakeWire wire;
        wire.Add(edge);
        wire.Add(out.Edge());
        wire.Add(TopoDS::Edge(far.Reversed()));
        wire.Add(back.Edge());
        if (wire.IsDone()) {
            BRepBuilderAPI_MakeFace flat(wire.Wire(), true);
            if (flat.IsDone() && BRepCheck_Analyzer(flat.Face()).IsValid()) {
                return flat.Face();
            }
        }
    }
    return BRepFill::Face(edge, far);
}

/// Faces that fan out from a loop that is not flat: every edge is joined to a copy of itself that is
/// made larger around the middle of the loop while keeping its height.
std::vector<TopoDS_Shape> FanSurround(const Loop& loop, const Block& block) {
    const double size = block.Size();
    std::vector<gp_XY> outline;
    for (const gp_Pnt& p : loop.points) {
        outline.emplace_back(p.X(), p.Y());
    }
    // The middle must see the whole outline. Try the likely places first, then search.
    double area = 0.0;
    gp_XY centroid(0.0, 0.0);
    for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
        const double cross = outline[i].Crossed(outline[i + 1]);
        area += cross;
        centroid += (outline[i] + outline[i + 1]) * cross;
    }
    std::vector<gp_XY> candidates;
    if (std::abs(area) > 1.0e-12 * size * size) {
        candidates.push_back(centroid / (3.0 * area));
    }
    candidates.emplace_back(0.5 * (loop.xLow + loop.xHigh), 0.5 * (loop.yLow + loop.yHigh));
    gp_XY center;
    double clearance = -1.0;
    for (const gp_XY& candidate : candidates) {
        if (clearance <= 0.0) {
            center = candidate;
            clearance = Clearance(outline, candidate, size);
        }
    }
    for (int i = 1; i < 12 && clearance <= 0.0; ++i) {
        for (int j = 1; j < 12; ++j) {
            const gp_XY candidate(loop.xLow + i / 12.0 * (loop.xHigh - loop.xLow),
                                  loop.yLow + j / 12.0 * (loop.yHigh - loop.yLow));
            if (const double here = Clearance(outline, candidate, size); here > clearance) {
                center = candidate;
                clearance = here;
            }
        }
    }
    if (clearance <= 1.0e-6 * size) {
        Fail(kWindingLine);
    }

    // Large enough that the copy lies around the whole block.
    double reach = 0.0;
    for (const double x : {block.xLow, block.xHigh}) {
        for (const double y : {block.yLow, block.yHigh}) {
            reach = std::max(reach, std::hypot(x - center.X(), y - center.Y()));
        }
    }
    const double factor = std::max(2.0, 1.3 * reach / clearance);

    std::vector<TopoDS_Edge> edges = loop.edges;
    if (edges.size() == 1) {
        // A face from a closed edge to its copy would need a seam. Two halves do not.
        const TopoDS_Edge whole = TopoDS::Edge(edges.front().Oriented(TopAbs_FORWARD));
        double first = 0.0;
        double last = 0.0;
        const occ::handle<Geom_Curve> curve = BRep_Tool::Curve(whole, first, last);
        if (curve.IsNull()) {
            Fail(kWindingLine);
        }
        BRepBuilderAPI_MakeEdge one(curve, first, 0.5 * (first + last));
        BRepBuilderAPI_MakeEdge two(curve, 0.5 * (first + last), last);
        if (!one.IsDone() || !two.IsDone()) {
            Fail(kWindingLine);
        }
        edges = {one.Edge(), two.Edge()};
    }

    std::vector<TopoDS_Shape> faces;
    for (const TopoDS_Edge& turned : edges) {
        const TopoDS_Edge edge = TopoDS::Edge(turned.Oriented(TopAbs_FORWARD));
        Bnd_Box box;
        BRepBndLib::AddOptimal(edge, box, false, false);
        const double zLow = box.CornerMin().Z();
        const double zHigh = box.CornerMax().Z();
        TopoDS_Shape far;
        if (zHigh - zLow < 1.0e-7 * size) {
            // A level edge keeps its kind of curve, and its face is flat.
            gp_Trsf scale;
            scale.SetScale(gp_Pnt(center.X(), center.Y(), 0.5 * (zLow + zHigh)), factor);
            far = BRepBuilderAPI_Transform(edge, scale, true).Shape();
        } else {
            gp_GTrsf stretch;
            stretch.SetValue(1, 1, factor);
            stretch.SetValue(2, 2, factor);
            stretch.SetTranslationPart(gp_XYZ((1.0 - factor) * center.X(), (1.0 - factor) * center.Y(), 0.0));
            far = BRepBuilderAPI_GTransform(edge, stretch, true).Shape();
        }
        if (far.IsNull() || far.ShapeType() != TopAbs_EDGE) {
            Fail(kWindingLine);
        }
        const TopoDS_Face face = FanFace(edge, TopoDS::Edge(far));
        if (face.IsNull()) {
            Fail(kWindingLine);
        }
        faces.push_back(face);
    }
    return faces;
}

/// The face that closes a hole through the part.
TopoDS_Face ShutOff(const Loop& loop) {
    const char* const failure = "A hole through the part could not be closed off between the two halves. "
                                "Try another pull direction, or let the other half form the straight walls";
    BRepBuilderAPI_MakeFace flat(WireOf(loop), true);
    if (flat.IsDone() && BRepCheck_Analyzer(flat.Face()).IsValid()) {
        return flat.Face();
    }
    BRepFill_Filling filling;
    for (const TopoDS_Edge& edge : loop.edges) {
        filling.Add(edge, GeomAbs_C0);
    }
    filling.Build();
    if (!filling.IsDone() || filling.Face().IsNull() || !BRepCheck_Analyzer(filling.Face()).IsValid()) {
        Fail(failure);
    }
    return filling.Face();
}

// --- The two halves ------------------------------------------------------------------------------

/// One solid out of pieces that touch each other.
TopoDS_Shape Join(const std::vector<TopoDS_Shape>& pieces, Budget& budget) {
    if (pieces.empty()) {
        Fail(kNoHalves);
    }
    TopoDS_Shape joined = pieces.front();
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        ShapeList objects;
        ShapeList tools;
        objects.Append(joined);
        tools.Append(pieces[i]);
        BRepAlgoAPI_Fuse fuse;
        if (!Run(fuse, objects, tools, budget)) {
            Fail(kNoHalves);
        }
        joined = fuse.Shape();
    }
    if (pieces.size() > 1) {
        ShapeUpgrade_UnifySameDomain unify(joined, true, true, false);
        unify.Build();
        joined = unify.Shape();
    }
    const auto solids = SolidsOf(joined);
    if (solids.size() != 1) {
        Fail(kNoHalves);
    }
    return solids.front();
}

/// True when the halves, each moved its own way out by `step`, run into the part.
bool HitPart(const TopoDS_Shape& cavity, const TopoDS_Shape& core, const TopoDS_Solid& part, double step,
             double allowed, Budget& budget) {
    gp_Trsf up;
    up.SetTranslation(gp_Vec(0.0, 0.0, step));
    gp_Trsf down;
    down.SetTranslation(gp_Vec(0.0, 0.0, -step));
    // Both in one operation: they move apart, so they cannot get in each other's way.
    ShapeList objects;
    ShapeList tools;
    objects.Append(cavity.Moved(TopLoc_Location(up)));
    objects.Append(core.Moved(TopLoc_Location(down)));
    tools.Append(part);
    BRepAlgoAPI_Common common;
    if (!Run(common, objects, tools, budget)) {
        Fail("The mold halves could not be checked for opening. Try another pull direction or other margins");
    }
    return VolumeOf(common.Shape()) > allowed;
}

TopoDS_Solid PartInMoldFrame(const Shape& part, const gp_Trsf& toMold) {
    const TopoDS_Shape& given = UnwrapShape(part);
    if (given.IsNull()) {
        Fail("There is no part to make a mold for");
    }
    const auto solids = SolidsOf(given);
    if (solids.size() != 1) {
        Fail("A mold needs exactly one solid part");
    }
    // A true copy: nothing that happens here may change the part of the caller.
    BRepBuilderAPI_Transform place(solids.front(), toMold, true);
    if (!place.IsDone() || place.Shape().IsNull() || place.Shape().ShapeType() != TopAbs_SOLID) {
        Fail("The part could not be prepared for the mold");
    }
    TopoDS_Solid solid = TopoDS::Solid(place.Shape());
    if (!BRepCheck_Analyzer(solid).IsValid()) {
        Fail("The part is not a sound solid. Repair it before making a mold");
    }
    if (VolumeOf(solid) < 0.0) {
        solid.Reverse(); // Inside out: the normals must point out of the material
    }
    if (!(VolumeOf(solid) > 0.0)) {
        Fail("The part has no volume");
    }
    if (SubShapes(solid, TopAbs_SHELL).Extent() != 1) {
        Fail("The part has a closed hollow space inside that no mold half can reach. Open it or fill it first");
    }
    return solid;
}

MoldHalves Solve(const Shape& part, const MoldSpec& spec) {
    const double pullLength = std::hypot(spec.pull.x, spec.pull.y, spec.pull.z);
    if (!std::isfinite(pullLength) || !(pullLength > 1.0e-12)) {
        Fail("The pull direction has no length");
    }
    if (!(spec.sideMargin > 0.0) || !(spec.cavityMargin > 0.0) || !(spec.coreMargin > 0.0) ||
        !std::isfinite(spec.sideMargin + spec.cavityMargin + spec.coreMargin)) {
        Fail("The margins of the mold block must be larger than zero");
    }
    if (!(spec.shrinkage >= -50.0) || !(spec.shrinkage <= 100.0)) {
        Fail("The shrinkage must be between -50 and 100 percent");
    }
    Budget budget;

    // The mold frame keeps the world axes when the pull is the world z, so the block stays square to them.
    const gp_Dir pull(spec.pull.x, spec.pull.y, spec.pull.z);
    const bool upright = std::hypot(pull.X(), pull.Y()) < 1.0e-9;
    const gp_Ax3 frame(gp::Origin(), pull, upright ? gp::DX() : gp_Dir(-pull.Y(), pull.X(), 0.0));
    gp_Trsf turn;
    turn.SetTransformation(frame);
    gp_Trsf scale;
    scale.SetScale(gp::Origin(), 1.0 + spec.shrinkage / 100.0);
    const gp_Trsf toMold = turn * scale;
    const gp_Trsf toWorld = turn.Inverted();

    TopoDS_Solid solid = PartInMoldFrame(part, toMold);
    const double partVolume = VolumeOf(solid);

    // Divide the faces that look both up and down.
    std::vector<TopoDS_Edge> silhouettes;
    const ShapeMap given = SubShapes(solid, TopAbs_FACE);
    for (int i = 1; i <= given.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(given.FindKey(i));
        const Tilt tilt(SampleFace(face));
        if (tilt.Up() && tilt.Down()) {
            const auto edges = SilhouetteEdges(face);
            silhouettes.insert(silhouettes.end(), edges.begin(), edges.end());
        }
        budget.Check();
    }
    if (!silhouettes.empty()) {
        solid = DivideFaces(solid, silhouettes, budget);
    }

    Bnd_Box bounds;
    BRepBndLib::AddOptimal(solid, bounds, false, false);
    const gp_Pnt low = bounds.CornerMin();
    const gp_Pnt high = bounds.CornerMax();
    const double partSize = low.Distance(high);
    const Block block{low.X() - spec.sideMargin, high.X() + spec.sideMargin, low.Y() - spec.sideMargin,
                      high.Y() + spec.sideMargin, low.Z() - spec.coreMargin, high.Z() + spec.cavityMargin};

    const PartFaces faces = AssignHalves(solid, spec.wallsToCore, partSize);
    budget.Check();
    const std::vector<Loop> loops = PartingLoops(solid, faces, partSize);
    const bool flat = loops.front().zHigh - loops.front().zLow < 1.0e-5 * partSize;

    ShapeList knives;
    const TopoDS_Face level = flat ? FlatSurround(loops.front(), block) : TopoDS_Face();
    if (!level.IsNull()) {
        knives.Append(level);
    } else {
        for (const TopoDS_Shape& face : FanSurround(loops.front(), block)) {
            knives.Append(face);
        }
    }
    for (std::size_t i = 1; i < loops.size(); ++i) {
        knives.Append(ShutOff(loops[i]));
    }
    budget.Check();

    // The steel: the block with the part as a hollow. No boolean needed, the part lies well inside.
    BRepPrimAPI_MakeBox box(gp_Pnt(block.xLow, block.yLow, block.zLow), gp_Pnt(block.xHigh, block.yHigh, block.zHigh));
    const TopoDS_Shell skin = box.Shell();
    const TopoDS_Face top = box.TopFace();
    const TopoDS_Face bottom = box.BottomFace();
    TopoDS_Solid steel;
    BRep_Builder builder;
    builder.MakeSolid(steel);
    builder.Add(steel, skin);
    builder.Add(steel, SubShapes(solid, TopAbs_SHELL).FindKey(1).Reversed());
    const double blockVolume = (block.xHigh - block.xLow) * (block.yHigh - block.yLow) * (block.zHigh - block.zLow);

    ShapeList objects;
    objects.Append(steel);
    BRepAlgoAPI_Splitter splitter;
    if (!Run(splitter, objects, knives, budget)) {
        Fail(kNoHalves);
    }

    // Every piece belongs to the half whose faces of the part it carries.
    enum Mark { kCavityFace = 1, kCoreFace = 2, kTop = 4, kBottom = 8 };
    NCollection_IndexedDataMap<TopoDS_Shape, int, TopTools_ShapeMapHasher> marks;
    const auto mark = [&](const TopoDS_Shape& face, int value) {
        const ShapeList& images = splitter.Modified(face);
        if (images.IsEmpty()) {
            marks.Add(face, value);
        }
        for (const TopoDS_Shape& image : images) {
            marks.Add(image, value);
        }
    };
    for (int i = 1; i <= faces.faces.Extent(); ++i) {
        const bool inCavity = faces.half[static_cast<std::size_t>(i - 1)] == Half::Cavity;
        mark(faces.faces.FindKey(i), inCavity ? kCavityFace : kCoreFace);
    }
    mark(top, kTop);
    mark(bottom, kBottom);
    std::vector<TopoDS_Shape> cavityPieces;
    std::vector<TopoDS_Shape> corePieces;
    for (const TopoDS_Shape& piece : SolidsOf(splitter.Shape())) {
        int found = 0;
        for (TopExp_Explorer it(piece, TopAbs_FACE); it.More(); it.Next()) {
            if (const int* value = marks.Seek(it.Current())) {
                found |= *value;
            }
        }
        const bool cavity = (found & kCavityFace) != 0 || ((found & kCoreFace) == 0 && (found & kTop) != 0);
        const bool core = (found & kCoreFace) != 0 || ((found & kCavityFace) == 0 && (found & kBottom) != 0);
        if (cavity == core) {
            Fail(kNoHalves); // The parting surface leaks, or a piece hangs between its sheets
        }
        (cavity ? cavityPieces : corePieces).push_back(piece);
    }
    const TopoDS_Shape cavity = Join(cavityPieces, budget);
    const TopoDS_Shape core = Join(corePieces, budget);

    if (!BRepCheck_Analyzer(cavity).IsValid() || !BRepCheck_Analyzer(core).IsValid()) {
        Fail(kBadHalves);
    }
    const double cavityVolume = VolumeOf(cavity);
    const double coreVolume = VolumeOf(core);
    if (!(cavityVolume > 0.0) || !(coreVolume > 0.0) ||
        std::abs(blockVolume - partVolume - cavityVolume - coreVolume) > 1.0e-6 * blockVolume) {
        Fail(kBadHalves);
    }

    // The proof that the mold opens: neither half may run into the part on its way out.
    const double height = high.Z() - low.Z();
    for (const double step : {0.02 * height, 0.5 * height}) {
        if (HitPart(cavity, core, solid, step, 1.0e-6 * partVolume, budget)) {
            Fail(kUndercut);
        }
    }

    MoldHalves halves;
    halves.cavity = WrapShape(BRepBuilderAPI_Transform(cavity, toWorld, true).Shape());
    halves.core = WrapShape(BRepBuilderAPI_Transform(core, toWorld, true).Shape());
    halves.flat = flat;
    for (const Loop& loop : loops) {
        std::vector<Vec3> line;
        for (const gp_Pnt& point : loop.points) {
            const gp_Pnt world = point.Transformed(toWorld);
            line.push_back({world.X(), world.Y(), world.Z()});
        }
        halves.partingLines.push_back(std::move(line));
    }
    return halves;
}

} // namespace

Result<MoldHalves> SplitMold(const Shape& part, const MoldSpec& spec) {
    try {
        return Result<MoldHalves>::Success(Solve(part, spec));
    } catch (const Stop& stop) {
        return Result<MoldHalves>::Failure(stop.reason);
    } catch (const Standard_Failure&) {
        return Result<MoldHalves>::Failure(kBadHalves);
    } catch (const std::exception&) {
        return Result<MoldHalves>::Failure(kBadHalves);
    } catch (...) {
        return Result<MoldHalves>::Failure(kBadHalves);
    }
}

} // namespace spark3d::kernel
