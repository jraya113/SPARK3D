#include "spark3d/kernel/small_holes.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace spark3d::kernel {

namespace {

using EdgeFaces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

double Extent(const TopoDS_Wire& wire) {
    Bnd_Box box;
    for (TopExp_Explorer it(wire, TopAbs_EDGE); it.More(); it.Next()) {
        const TopoDS_Edge edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        constexpr int kSteps = 16;
        for (int i = 0; i <= kSteps; ++i) {
            box.Add(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / kSteps));
        }
    }
    if (box.IsVoid()) {
        return 0.0;
    }
    const gp_Pnt low = box.CornerMin();
    const gp_Pnt high = box.CornerMax();
    return std::max({high.X() - low.X(), high.Y() - low.Y(), high.Z() - low.Z()});
}

/// The material is outside of the round face, as around a hole.
bool IsHollow(const TopoDS_Face& face, const BRepAdaptor_Surface& surface) {
    const bool isDirect = surface.Cylinder().Position().Direct();
    return (face.Orientation() == TopAbs_REVERSED) == isDirect;
}

/// The faces that lie between small openings.
struct Wall {
    std::set<int> faces;
    std::set<int> openings;
    bool isHole = false;
};

struct Opening {
    TopoDS_Shape wire;
    std::set<int> edges;
};

Result<FilledHoles> Fill(const Shape& shape, double largest) {
    using Out = Result<FilledHoles>;
    const TopoDS_Shape& body = UnwrapShape(shape);
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    EdgeFaces neighbours;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, neighbours);

    std::vector<Opening> openings;
    std::map<int, std::pair<int, int>> openingOfEdge; // The opening, and the face it is in
    for (int f = 1; f <= faces.Extent(); ++f) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(f));
        const TopoDS_Wire outer = BRepTools::OuterWire(face);
        for (TopoDS_Iterator it(face); it.More(); it.Next()) {
            if (it.Value().ShapeType() != TopAbs_WIRE || it.Value().IsSame(outer) || Extent(TopoDS::Wire(it.Value())) > largest * 1.001) {
                continue;
            }
            Opening opening{it.Value(), {}};
            for (TopExp_Explorer e(it.Value(), TopAbs_EDGE); e.More(); e.Next()) {
                const int edge = neighbours.FindIndex(e.Current());
                opening.edges.insert(edge);
                openingOfEdge.emplace(edge, std::pair(static_cast<int>(openings.size()), f));
            }
            openings.push_back(std::move(opening));
        }
    }

    // From each opening, go over the faces behind it until the next small opening.
    std::vector<Wall> walls;
    std::map<int, std::size_t> wallOfFace;
    for (const auto& [startEdge, start] : openingOfEdge) {
        for (const TopoDS_Shape& first : neighbours.FindFromIndex(startEdge)) {
            const int firstFace = faces.FindIndex(first);
            if (firstFace == start.second || wallOfFace.contains(firstFace)) {
                continue;
            }
            Wall wall;
            wall.openings.insert(start.first);
            bool hasRound = false;
            bool fits = true;
            std::vector<int> open{firstFace};
            wall.faces.insert(firstFace);
            constexpr std::size_t kMostFaces = 40;
            while (!open.empty() && fits) {
                const int f = open.back();
                open.pop_back();
                const TopoDS_Face face = TopoDS::Face(faces.FindKey(f));
                const BRepAdaptor_Surface surface(face);
                if (surface.GetType() == GeomAbs_Cylinder) {
                    hasRound = true;
                    fits = IsHollow(face, surface);
                } else {
                    fits = surface.GetType() == GeomAbs_Plane || surface.GetType() == GeomAbs_Cone;
                }
                for (TopExp_Explorer e(face, TopAbs_EDGE); e.More() && fits; e.Next()) {
                    const int edge = neighbours.FindIndex(e.Current());
                    if (const auto at = openingOfEdge.find(edge); at != openingOfEdge.end()) {
                        wall.openings.insert(at->second.first);
                        if (at->second.second != f) {
                            continue; // The face with the opening is on the other side.
                        }
                    }
                    for (const TopoDS_Shape& next : neighbours.FindFromIndex(edge)) {
                        const int n = faces.FindIndex(next);
                        if (wall.faces.insert(n).second) {
                            open.push_back(n);
                        }
                    }
                }
                fits = fits && wall.faces.size() <= kMostFaces;
            }
            wall.isHole = fits && hasRound;
            for (const int f : wall.faces) {
                wallOfFace.emplace(f, walls.size());
            }
            walls.push_back(std::move(wall));
        }
    }

    // An opening can only be closed when everything behind it goes, and the other way round.
    std::set<int> kept;
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& wall : walls) {
            const bool touchesKept = std::ranges::any_of(wall.openings, [&kept](int o) { return kept.contains(o); });
            if (wall.isHole && touchesKept) {
                wall.isHole = false;
                changed = true;
            }
            if (!wall.isHole) {
                for (const int o : wall.openings) {
                    changed = kept.insert(o).second || changed;
                }
            }
        }
    }

    FilledHoles out;
    BRepTools_ReShape change;
    std::set<int> removed;
    for (const auto& wall : walls) {
        if (wall.isHole) {
            ++out.holes;
            removed.insert(wall.faces.begin(), wall.faces.end());
        }
    }
    for (const int f : removed) {
        change.Remove(faces.FindKey(f));
    }
    std::set<int> closed;
    for (const auto& wall : walls) {
        if (wall.isHole) {
            closed.insert(wall.openings.begin(), wall.openings.end());
        }
    }
    for (const int o : closed) {
        change.Remove(openings[static_cast<std::size_t>(o)].wire);
    }
    const TopoDS_Shape filled = out.holes > 0 ? change.Apply(body) : body;
    if (filled.IsNull() || !BRepCheck_Analyzer(filled).IsValid()) {
        return Out::Failure("The small holes could not be filled");
    }
    for (TopExp_Explorer shell(filled, TopAbs_SHELL); shell.More(); shell.Next()) {
        if (!BRep_Tool::IsClosed(shell.Current())) {
            return Out::Failure("The small holes could not be filled");
        }
    }
    const ShapeMap after = SubShapes(filled, TopAbs_FACE);
    out.faceIndices.reserve(static_cast<std::size_t>(faces.Extent()));
    for (int f = 1; f <= faces.Extent(); ++f) {
        out.faceIndices.push_back(removed.contains(f) ? -1 : after.FindIndex(change.Apply(faces.FindKey(f))) - 1);
    }
    out.shape = WrapShape(filled);
    return Out::Success(std::move(out));
}

} // namespace

Result<FilledHoles> FillSmallHoles(const Shape& shape, double largest) {
    if (shape.IsNull() || IsMesh(shape)) {
        return Result<FilledHoles>::Failure("There is no solid with holes to fill");
    }
    return Guarded("The small holes could not be filled", [&]() { return Fill(shape, largest); });
}

} // namespace spark3d::kernel
