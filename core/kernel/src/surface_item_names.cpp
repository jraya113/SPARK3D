#include "solid_helpers.hpp"
#include "surface_joining.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Names for the faces and edges of the new solid, by the surfaces they come from.
namespace spark3d::kernel::joining {

namespace {

/// One name for each item. Items with the same name get what is beside them added, and then a number by their place.
std::vector<std::string> Unique(const std::vector<std::string>& names, const std::vector<std::string>& beside, const std::vector<gp_Pnt>& places) {
    std::vector<std::string> out = names;
    std::map<std::string, std::vector<std::size_t>> alike;
    for (std::size_t i = 0; i < names.size(); ++i) {
        alike[names[i]].push_back(i);
    }
    std::map<std::string, std::vector<std::size_t>> still;
    for (const auto& [name, items] : alike) {
        for (const std::size_t i : items) {
            out[i] = items.size() > 1 ? name + "(" + beside[i] + ")" : name;
            still[out[i]].push_back(i);
        }
    }
    for (auto& [name, items] : still) {
        const auto key = [&places](std::size_t i) { return std::tuple(places[i].X(), places[i].Y(), places[i].Z()); };
        std::stable_sort(items.begin(), items.end(), [&key](std::size_t a, std::size_t b) { return key(a) < key(b); });
        for (std::size_t k = 1; k < items.size(); ++k) {
            out[items[k]] = name + "#" + std::to_string(k + 1);
        }
    }
    return out;
}

std::string Listed(const std::set<std::string>& names) {
    std::string text;
    for (const auto& name : names) {
        text += (text.empty() ? "" : "-") + name;
    }
    return text;
}

const Piece* SourceOf(const TopoDS_Face& face, const Piece& own, const std::vector<Piece>& pieces) {
    const auto from = std::find_if(pieces.begin(), pieces.end(), [&](const Piece& p) {
        return p.IsBasic() ? IsSameSurface(p, own, 1.0e-4) : BRep_Tool::Surface(p.face) == BRep_Tool::Surface(face);
    });
    return from != pieces.end() ? &*from : nullptr;
}

/// On which side of its surface the solid of a face lies. The answer depends only on the surface, not on its frame.
bool IsBehind(const TopoDS_Face& face, const Piece& own) {
    const BRepAdaptor_Surface surface(face);
    gp_Pnt at;
    gp_Vec alongU, alongV;
    surface.D1(0.5 * (own.u0 + own.u1), 0.5 * (own.v0 + own.v1), at, alongU, alongV);
    gp_Vec out = alongU.Crossed(alongV);
    if (face.Orientation() == TopAbs_REVERSED) {
        out.Reverse();
    }
    gp_Vec ahead(own.place.Direction());
    if (own.type == GeomAbs_Plane || !own.IsBasic()) {
        for (const double c : {ahead.X(), ahead.Y(), ahead.Z()}) {
            if (std::abs(c) > 0.5) { // One of the three is always larger than that.
                ahead = c < 0.0 ? ahead.Reversed() : ahead;
                break;
            }
        }
    } else if (own.type == GeomAbs_Sphere) {
        ahead = gp_Vec(own.place.Location(), at);
    } else {
        const gp_Vec to(own.place.Location(), at);
        ahead = to - gp_Vec(own.place.Direction()) * to.Dot(gp_Vec(own.place.Direction()));
        if (own.type == GeomAbs_Torus && ahead.Magnitude() > Precision::Confusion()) {
            ahead = to - ahead.Normalized() * own.radius;
        }
    }
    return out.Dot(ahead) > 0.0;
}

void NameItemsAs(Joined& joined, std::vector<std::string> faceNames) {
    using Owners = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;
    const TopoDS_Shape& solid = UnwrapShape(joined.shape);
    const ShapeMap faces = SubShapes(solid, TopAbs_FACE), edges = SubShapes(solid, TopAbs_EDGE);
    std::vector<std::string> besideFaces, edgeNames, besideEdges;
    std::vector<gp_Pnt> facePlaces, edgePlaces;
    faceNames.resize(static_cast<std::size_t>(faces.Extent()), "other");
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const Piece own = PieceOf(face);
        const BRepAdaptor_Surface surface(face);
        facePlaces.push_back(surface.Value(0.5 * (own.u0 + own.u1), 0.5 * (own.v0 + own.v1)));
    }
    const auto namesAt = [&](const Owners& owners, const TopoDS_Shape& item) {
        std::set<std::string> names;
        if (const auto* found = owners.Seek(item)) {
            for (const auto& face : *found) {
                names.insert(faceNames[static_cast<std::size_t>(faces.FindIndex(face)) - 1]);
            }
        }
        return names;
    };
    Owners ofEdge, ofCorner;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, ofEdge);
    TopExp::MapShapesAndAncestors(solid, TopAbs_VERTEX, TopAbs_FACE, ofCorner);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edges.FindKey(i));
        const auto sides = namesAt(ofEdge, edge);
        std::set<std::string> ends;
        for (TopExp_Explorer it(edge, TopAbs_VERTEX); it.More(); it.Next()) {
            ends.merge(namesAt(ofCorner, it.Current()));
        }
        for (const auto& side : sides) {
            ends.erase(side);
        }
        edgeNames.push_back(Listed(sides));
        besideEdges.push_back(Listed(ends));
        if (BRep_Tool::Degenerated(edge)) {
            edgePlaces.push_back(BRep_Tool::Pnt(TopExp::FirstVertex(edge)));
        } else {
            const BRepAdaptor_Curve curve(edge);
            edgePlaces.push_back(curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
        }
    }
    for (int i = 1; i <= faces.Extent(); ++i) {
        std::set<std::string> neighbors;
        for (TopExp_Explorer it(faces.FindKey(i), TopAbs_EDGE); it.More(); it.Next()) {
            neighbors.merge(namesAt(ofEdge, it.Current()));
        }
        neighbors.erase(faceNames[static_cast<std::size_t>(i) - 1]);
        besideFaces.push_back(Listed(neighbors));
    }
    joined.faceNames = Unique(faceNames, besideFaces, facePlaces);
    joined.edgeNames = Unique(edgeNames, besideEdges, edgePlaces);
}

} // namespace

std::optional<std::uint64_t> KeyOf(const TopoDS_Shape& space, const std::vector<Piece>& pieces) {
    std::set<std::string> sides;
    for (TopExp_Explorer it(space, TopAbs_FACE); it.More(); it.Next()) {
        const TopoDS_Face face = TopoDS::Face(it.Current());
        const Piece own = PieceOf(face);
        const Piece* const from = SourceOf(face, own, pieces);
        if (!from) {
            return std::nullopt;
        }
        sides.insert(from->name + (IsBehind(face, own) ? "<" : ">"));
    }
    std::uint64_t key = 14695981039346656037ULL; // FNV-1a, because std::hash differs between computers
    for (const char c : Listed(sides)) {
        key = (key ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    }
    return key;
}

void NameItems(Joined& joined, const std::vector<Piece>& pieces) {
    const ShapeMap faces = SubShapes(UnwrapShape(joined.shape), TopAbs_FACE);
    std::vector<std::string> names;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const Piece* const from = SourceOf(face, PieceOf(face), pieces);
        names.push_back(from ? from->name : "other");
    }
    NameItemsAs(joined, std::move(names));
}

} // namespace spark3d::kernel::joining

namespace spark3d::kernel {

using namespace joining;

void NameBySurfaces(Joined& joined, std::vector<std::string> surfaceOfFace) { NameItemsAs(joined, std::move(surfaceOfFace)); }

} // namespace spark3d::kernel
