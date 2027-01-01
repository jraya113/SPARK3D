#include "mold_dividing.hpp"

#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Surface.hxx>
#include <NCollection_HArray1.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_XY.hxx>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

// Where the faces of a part turn from one half of the mold to the other.
namespace spark3d::kernel::mold {

namespace {

constexpr int kSampleGrid = 10;    // Sample points per direction on a face
constexpr int kOutlineGrid = 48;   // Cells per direction when a silhouette is traced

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

/// Finds the lines of a face where its normal lies level
class LevelTracing {
public:
    LevelTracing(const BRepAdaptor_Surface& surface, double u0, double u1, double v0, double v1)
        : surface_(surface), u0_(u0), u1_(u1), v0_(v0), v1_(v1) {}

    std::vector<Trace> Run();

private:
    double LevelAt(double u, double v);
    char& Node(int i, int j);
    int Crossing(bool right, int i, int j);
    void Link(int a, int b);
    void LinkCells();
    void Walk(int start);

    const BRepAdaptor_Surface& surface_;
    double u0_;
    double u1_;
    double v0_;
    double v1_;
    int n_ = 0;
    double du_ = 0.0;
    double dv_ = 0.0;
    std::vector<char> above_;
    std::map<int, gp_Pnt2d> crossings_;
    std::map<int, std::vector<int>> links_;
    std::vector<Trace> traces_;
    std::map<int, bool> used_;
};

std::vector<Trace> LevelTracing::Run() {
    n_ = kOutlineGrid;
    du_ = (u1_ - u0_) / n_;
    dv_ = (v1_ - v0_) / n_;
    above_ = std::vector<char>(static_cast<std::size_t>((n_ + 1) * (n_ + 1)));
    for (int j = 0; j <= n_; ++j) {
        for (int i = 0; i <= n_; ++i) {
            Node(i, j) = LevelAt(u0_ + i * du_, v0_ + j * dv_) >= 0.0 ? 1 : 0;
        }
    }

    // A crossing sits on the grid line that leaves node (i, j) to the right or upwards.

    LinkCells();

    // Every crossing has one or two neighbors, so the links form plain chains and rings.
    for (const auto& [id, neighbors] : links_) {
        if (neighbors.size() == 1 && !used_[id]) {
            Walk(id);
        }
    }
    for (const auto& [id, neighbors] : links_) {
        if (!used_[id]) {
            Walk(id);
        }
    }
    return traces_;
}

double LevelTracing::LevelAt(double u, double v) {
    return Level(surface_, u0_, u1_, v0_, v1_, u, v);
}

char& LevelTracing::Node(int i, int j) {
    return above_[static_cast<std::size_t>(j * (n_ + 1) + i)];
}

int LevelTracing::Crossing(bool right, int i, int j) {
    const int id = (right ? 0 : (n_ + 1) * (n_ + 1)) + j * (n_ + 1) + i;
    if (crossings_.find(id) == crossings_.end()) {
        gp_Pnt2d a(u0_ + i * du_, v0_ + j * dv_);
        gp_Pnt2d b = right ? gp_Pnt2d(a.X() + du_, a.Y()) : gp_Pnt2d(a.X(), a.Y() + dv_);
        const bool aboveAtA = Node(i, j) != 0;
        for (int step = 0; step < 52; ++step) {
            const gp_Pnt2d middle(0.5 * (a.X() + b.X()), 0.5 * (a.Y() + b.Y()));
            ((LevelAt(middle.X(), middle.Y()) >= 0.0) == aboveAtA ? a : b) = middle;
        }
        crossings_[id] = gp_Pnt2d(0.5 * (a.X() + b.X()), 0.5 * (a.Y() + b.Y()));
    }
    return id;
}

void LevelTracing::Link(int a, int b) {
    links_[a].push_back(b);
    links_[b].push_back(a);
}

void LevelTracing::LinkCells() {
    for (int j = 0; j < n_; ++j) {
        for (int i = 0; i < n_; ++i) {
            const bool a = Node(i, j) != 0;
            const bool b = Node(i + 1, j) != 0;
            const bool c = Node(i + 1, j + 1) != 0;
            const bool d = Node(i, j + 1) != 0;
            const int count = (a != b ? 1 : 0) + (b != c ? 1 : 0) + (c != d ? 1 : 0) + (d != a ? 1 : 0);
            if (count == 0) {
                continue;
            }
            if (count == 4) {
                // Two lines pass through the cell. The middle tells which corners they cut off.
                const bool middle = LevelAt(u0_ + (i + 0.5) * du_, v0_ + (j + 0.5) * dv_) >= 0.0;
                if (middle == a) {
                    Link(Crossing(true, i, j), Crossing(false, i + 1, j));
                    Link(Crossing(true, i, j + 1), Crossing(false, i, j));
                } else {
                    Link(Crossing(false, i, j), Crossing(true, i, j));
                    Link(Crossing(false, i + 1, j), Crossing(true, i, j + 1));
                }
                continue;
            }
            std::vector<int> ends;
            if (a != b) {
                ends.push_back(Crossing(true, i, j));
            }
            if (b != c) {
                ends.push_back(Crossing(false, i + 1, j));
            }
            if (c != d) {
                ends.push_back(Crossing(true, i, j + 1));
            }
            if (d != a) {
                ends.push_back(Crossing(false, i, j));
            }
            Link(ends[0], ends[1]);
        }
    }
}

void LevelTracing::Walk(int start) {
    Trace trace;
    int current = start;
    while (true) {
        used_[current] = true;
        trace.points.push_back(crossings_[current]);
        int next = -1;
        for (const int candidate : links_[current]) {
            if (!used_[candidate]) {
                next = candidate;
                break;
            }
        }
        if (next < 0) {
            break;
        }
        current = next;
    }
    const auto& last = links_[current];
    trace.closed = trace.points.size() > 2 && std::find(last.begin(), last.end(), start) != last.end();
    traces_.push_back(std::move(trace));
}

/// Traces where the normal of the surface is level, over the whole parameter rectangle of the face.
/// Works on a grid: every crossing of a grid line is refined until it is exact, so for a cylinder,
/// a cone and an upright sphere or torus the points lie exactly on one straight parameter line.
std::vector<Trace> TraceLevelNormal(const BRepAdaptor_Surface& surface, double u0, double u1, double v0, double v1) {
    return LevelTracing(surface, u0, u1, v0, v1).Run();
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

} // namespace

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

} // namespace spark3d::kernel::mold
