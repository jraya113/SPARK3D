#include "mold_dividing.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <ElSLib.hxx>
#include <Extrema_ExtPC.hxx>
#include <Geom2d_Curve.hxx>
#include <TopAbs_State.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

// Cuts across upright walls, which belong to neither half.
namespace spark3d::kernel::mold {

namespace {

bool OnCut(const WallCut& cut, const gp_Pnt& point, double tolerance) {
    const gp_Vec along(cut.from, cut.to);
    const gp_Vec to(cut.from, point);
    const double t = std::clamp(to.Dot(along) / along.SquareMagnitude(), 0.0, 1.0);
    return point.Distance(cut.from.Translated(along * t)) < tolerance;
}

/// The ends of the lines where the part turns from looking up to looking down: the silhouettes that
/// were traced, and the edges that already lie on such a line, like the seam of a round face.
std::vector<gp_Pnt> SilhouetteEnds(const TopoDS_Solid& solid, const ShapeMap& faces, const std::vector<Tilt>& tilts,
                                   const std::vector<TopoDS_Edge>& silhouettes, double tolerance) {
    std::vector<TopoDS_Edge> lines = silhouettes;
    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int e = 1; e <= owners.Extent(); ++e) {
        const TopoDS_Edge edge = TopoDS::Edge(owners.FindKey(e));
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        // Round on both sides, with a level normal all along: sharp edges are no silhouettes.
        bool up = false;
        bool down = false;
        bool level = true;
        for (const TopoDS_Shape& owner : owners.FindFromIndex(e)) {
            const TopoDS_Face face = TopoDS::Face(owner);
            const Tilt& tilt = tilts[static_cast<std::size_t>(faces.FindIndex(face) - 1)];
            up = up || tilt.Up();
            down = down || tilt.Down();
            double first = 0.0;
            double last = 0.0;
            const occ::handle<Geom2d_Curve> curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
            level = level && (tilt.Up() || tilt.Down()) && !curve.IsNull();
            const BRepAdaptor_Surface surface(face);
            for (int k = 0; k < 3 && level; ++k) {
                const gp_Pnt2d uv = curve->Value(first + (k + 0.5) / 3.0 * (last - first));
                gp_Pnt point;
                gp_Vec normal;
                level = NormalAt(surface, uv.X(), uv.Y(), point, normal) && std::abs(normal.Z()) < kLevel;
            }
        }
        if (up && down && level) {
            lines.push_back(edge);
        }
    }

    std::vector<gp_Pnt> ends;
    for (const TopoDS_Edge& edge : lines) {
        TopoDS_Vertex first;
        TopoDS_Vertex last;
        TopExp::Vertices(edge, first, last);
        if (first.IsNull() || last.IsNull() || first.IsSame(last)) {
            continue;
        }
        for (const gp_Pnt& end : {BRep_Tool::Pnt(first), BRep_Tool::Pnt(last)}) {
            if (std::none_of(ends.begin(), ends.end(), [&](const gp_Pnt& known) {
                    return known.Distance(end) < tolerance;
                })) {
                ends.push_back(end);
            }
        }
    }
    return ends;
}

/// True when the point lies on an edge of the face.
bool OnBorder(const TopoDS_Shape& face, const gp_Pnt& point, double tolerance) {
    for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        if (point.Distance(curve.Value(curve.FirstParameter())) < tolerance ||
            point.Distance(curve.Value(curve.LastParameter())) < tolerance) {
            return true;
        }
        const Extrema_ExtPC nearest(point, curve, curve.FirstParameter(), curve.LastParameter());
        for (int k = 1; nearest.IsDone() && k <= nearest.NbExt(); ++k) {
            if (std::sqrt(nearest.SquareDistance(k)) < tolerance) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

bool IsCutEdge(const TopoDS_Edge& edge, const std::vector<WallCut>& cuts, double tolerance) {
    if (cuts.empty() || BRep_Tool::Degenerated(edge)) {
        return false;
    }
    const BRepAdaptor_Curve curve(edge);
    if (curve.GetType() != GeomAbs_Line) {
        return false;
    }
    const gp_Pnt first = curve.Value(curve.FirstParameter());
    const gp_Pnt last = curve.Value(curve.LastParameter());
    return std::any_of(cuts.begin(), cuts.end(), [&](const WallCut& cut) {
        return OnCut(cut, first, tolerance) && OnCut(cut, last, tolerance);
    });
}

std::vector<WallCut> WallCuts(const TopoDS_Solid& solid, const ShapeMap& faces, const std::vector<Tilt>& tilts,
                              const std::vector<TopoDS_Edge>& silhouettes, double size) {
    std::vector<WallCut> cuts;
    const double tolerance = 1.0e-6 * size + 1.0e-7;
    const std::vector<gp_Pnt> ends = SilhouetteEnds(solid, faces, tilts, silhouettes, tolerance);
    if (ends.size() < 2) {
        return cuts;
    }

    // Flat walls in one plane that share an edge count as one wall: a cap often comes in pieces.
    struct Wall {
        gp_Pln plane;
        std::vector<int> faces; // From 1
    };
    std::vector<Wall> walls;
    std::vector<int> wallOf(static_cast<std::size_t>(faces.Extent()) + 1, -1);
    Ancestors owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        if (wallOf[static_cast<std::size_t>(i)] >= 0 || surface.GetType() != GeomAbs_Plane ||
            std::abs(surface.Plane().Axis().Direction().Z()) > kLevel) {
            continue;
        }
        Wall wall{surface.Plane(), {i}};
        wallOf[static_cast<std::size_t>(i)] = static_cast<int>(walls.size());
        for (std::size_t next = 0; next < wall.faces.size(); ++next) {
            for (TopExp_Explorer it(faces.FindKey(wall.faces[next]), TopAbs_EDGE); it.More(); it.Next()) {
                for (const TopoDS_Shape& other : owners.FindFromKey(it.Current())) {
                    const int index = faces.FindIndex(other);
                    const BRepAdaptor_Surface beside(TopoDS::Face(other));
                    if (wallOf[static_cast<std::size_t>(index)] < 0 && beside.GetType() == GeomAbs_Plane &&
                        beside.Plane().Axis().Direction().IsParallel(wall.plane.Axis().Direction(), 1.0e-9) &&
                        wall.plane.Distance(beside.Plane().Location()) < tolerance) {
                        wallOf[static_cast<std::size_t>(index)] = static_cast<int>(walls.size());
                        wall.faces.push_back(index);
                    }
                }
            }
        }
        walls.push_back(std::move(wall));
    }

    for (const Wall& wall : walls) {
        std::vector<std::unique_ptr<BRepTopAdaptor_FClass2d>> within; // Cannot be copied or moved
        std::vector<gp_Pln> planes; // Of each piece: they can differ in where their parameters start
        within.reserve(wall.faces.size());
        for (const int index : wall.faces) {
            const TopoDS_Face face = TopoDS::Face(faces.FindKey(index));
            within.push_back(std::make_unique<BRepTopAdaptor_FClass2d>(face, tolerance));
            planes.push_back(BRepAdaptor_Surface(face).Plane());
        }
        // On the border of two pieces is inside the wall.
        const auto state = [&](const gp_Pnt& point) {
            int border = 0;
            for (std::size_t k = 0; k < within.size(); ++k) {
                double u = 0.0;
                double v = 0.0;
                ElSLib::Parameters(planes[k], point, u, v);
                const TopAbs_State here = within[k]->Perform(gp_Pnt2d(u, v));
                if (here == TopAbs_IN) {
                    return TopAbs_IN;
                }
                border += here == TopAbs_ON ? 1 : 0;
            }
            return border > 1 ? TopAbs_IN : (border == 1 ? TopAbs_ON : TopAbs_OUT);
        };
        std::vector<gp_Pnt> here;
        for (const gp_Pnt& end : ends) {
            const bool onWall = wall.plane.Distance(end) < tolerance &&
                                std::any_of(wall.faces.begin(), wall.faces.end(), [&](int index) {
                                    return OnBorder(faces.FindKey(index), end, tolerance);
                                });
            if (onWall) {
                here.push_back(end);
            }
        }
        if (here.size() != 2 || here[0].Distance(here[1]) < 1.0e-4 * size) {
            continue;
        }
        const gp_Vec across(here[0], here[1]);
        int inside = 0;
        int outside = 0;
        for (int k = 1; k < 16; ++k) {
            (state(here[0].Translated(across * (k / 16.0))) == TopAbs_IN ? inside : outside) += 1;
        }
        if (outside == 0) {
            cuts.push_back({here[0], here[1]});
            continue;
        }
        if (inside != 0) {
            continue; // In and out of the wall, or along its border: no clean cut
        }
        // From each end outwards to where the wall stops.
        std::vector<WallCut> outwards;
        for (int k = 0; k < 2; ++k) {
            const gp_Pnt start = here[static_cast<std::size_t>(k)];
            const gp_Vec way = (k == 0 ? -1.0 : 1.0) * across.Normalized();
            const double stride = 5.0e-3 * size;
            double reach = 0.0;
            while (reach < 2.0 * size && state(start.Translated(way * (reach + stride))) == TopAbs_IN) {
                reach += stride;
            }
            if (reach <= 0.0 || reach >= 2.0 * size) {
                break;
            }
            // The border lies in the middle of the thin band that counts as "on" it.
            double stillIn = reach;
            double notIn = reach + stride;
            double notOut = reach;
            double out = reach + 2.0 * stride;
            for (int step = 0; step < 50; ++step) {
                const double a = 0.5 * (stillIn + notIn);
                (state(start.Translated(way * a)) == TopAbs_IN ? stillIn : notIn) = a;
                const double b = 0.5 * (notOut + out);
                (state(start.Translated(way * b)) != TopAbs_OUT ? notOut : out) = b;
            }
            outwards.push_back({start, start.Translated(way * (0.5 * (stillIn + out)))});
        }
        if (outwards.size() == 2) {
            cuts.insert(cuts.end(), outwards.begin(), outwards.end());
        }
    }
    return cuts;
}

} // namespace spark3d::kernel::mold
