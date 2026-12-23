// Undoes trims of a surface, takes bodies apart into faces, and turns surfaces over.
#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>

#include <algorithm>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using Faces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

bool HasSolid(const TopoDS_Shape& shape) {
    return !SubShapes(shape, TopAbs_SOLID).IsEmpty();
}

/// True when nothing else is attached to any edge of this wire.
bool IsOpen(const TopoDS_Shape& wire, const TopoDS_Shape& face, const Faces& beside) {
    for (TopExp_Explorer edge(wire, TopAbs_EDGE); edge.More(); edge.Next()) {
        for (const TopoDS_Shape& other : beside.FindFromKey(edge.Current())) {
            if (!other.IsSame(face)) {
                return false;
            }
        }
    }
    return true;
}

/// What to take off one face.
struct Opened {
    std::set<int> holes; // Index of the wire in the face
    bool outline = false;
};

/// The face without some of its holes. Without its outline, it reaches as far as its surface was made,
/// or fills the rectangle around it on a surface that has no end of its own.
TopoDS_Shape Restored(const TopoDS_Face& face, const Opened& opened) {
    const TopoDS_Face forward = TopoDS::Face(face.Oriented(TopAbs_FORWARD));
    const TopoDS_Wire outer = BRepTools::OuterWire(forward);
    const BRep_Builder builder;
    TopoDS_Face made;
    if (opened.outline) {
        TopLoc_Location place;
        Handle(Geom_Surface) surface = BRep_Tool::Surface(face, place);
        if (const auto trimmed = Handle(Geom_RectangularTrimmedSurface)::DownCast(surface); !trimmed.IsNull()) {
            surface = trimmed->BasisSurface();
        }
        double u0 = 0.0;
        double u1 = 0.0;
        double v0 = 0.0;
        double v1 = 0.0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const GeomAdaptor_Surface kind(surface);
        const bool isFree = kind.GetType() == GeomAbs_BSplineSurface || kind.GetType() == GeomAbs_BezierSurface;
        if (isFree || (kind.GetType() == GeomAbs_SurfaceOfExtrusion && !kind.IsUPeriodic())) {
            u0 = std::min(u0, kind.FirstUParameter());
            u1 = std::max(u1, kind.LastUParameter());
        }
        if (isFree) {
            v0 = std::min(v0, kind.FirstVParameter());
            v1 = std::max(v1, kind.LastVParameter());
        }
        if (Precision::IsInfinite(u0) || Precision::IsInfinite(u1) || Precision::IsInfinite(v0) || Precision::IsInfinite(v1)) {
            return {};
        }
        const BRepBuilderAPI_MakeFace whole(surface, u0, u1, v0, v1, Precision::Confusion());
        if (!whole.IsDone()) {
            return {};
        }
        made = whole.Face();
        made.Location(place);
    } else {
        made = TopoDS::Face(forward.EmptyCopied());
        builder.Add(made, outer);
    }
    int index = 0;
    for (TopoDS_Iterator wire(forward); wire.More(); wire.Next(), ++index) {
        if (!wire.Value().IsSame(outer) && !opened.holes.contains(index)) {
            builder.Add(made, wire.Value());
        }
    }
    return made.Oriented(face.Orientation());
}

/// These faces in groups that hang together, each as one shell, or as a face when it is alone.
std::vector<TopoDS_Shape> Groups(const std::vector<TopoDS_Shape>& faces, bool each) {
    std::vector<std::size_t> group(faces.size());
    std::iota(group.begin(), group.end(), std::size_t{0});
    if (!each) {
        ShapeMap edges;
        std::map<int, std::size_t> firstWith;
        for (std::size_t i = 0; i < faces.size(); ++i) {
            for (TopExp_Explorer edge(faces[i], TopAbs_EDGE); edge.More(); edge.Next()) {
                const auto [known, isNew] = firstWith.try_emplace(edges.Add(edge.Current()), i);
                const std::size_t from = group[i];
                const std::size_t to = group[known->second];
                if (!isNew && from != to) {
                    std::ranges::replace(group, std::max(from, to), std::min(from, to));
                }
            }
        }
    }
    std::vector<TopoDS_Shape> parts;
    const BRep_Builder builder;
    for (std::size_t root = 0; root < faces.size(); ++root) {
        const auto count = std::ranges::count(group, root);
        if (count == 1) {
            parts.push_back(CopyOf(faces[root]));
        } else if (count > 1) {
            TopoDS_Shell shell;
            builder.MakeShell(shell);
            for (std::size_t i = root; i < faces.size(); ++i) {
                if (group[i] == root) {
                    builder.Add(shell, faces[i]);
                }
            }
            shell.Closed(BRep_Tool::IsClosed(shell));
            parts.push_back(CopyOf(shell));
        }
    }
    return parts;
}

} // namespace

Result<Shape> Untrim(const Shape& surface, const UntrimSpec& spec) {
    return Guarded("The trim could not be undone", [&]() -> Out {
        const TopoDS_Shape body = CopyOf(UnwrapShape(surface));
        if (HasSolid(body)) {
            return Out::Failure("Untrim works on surfaces. Take the solid apart with Unstitch first");
        }
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        Faces beside;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, beside);
        const char* attached = "Another face is attached to this edge. Take the face off with Unstitch first";
        std::map<int, Opened> opened;
        for (const int index : spec.faces) {
            if (index < 0 || index >= faces.Extent()) {
                return Out::Failure("A face is missing");
            }
            const TopoDS_Face face = TopoDS::Face(faces(index + 1).Oriented(TopAbs_FORWARD));
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            Opened& own = opened[index + 1];
            int at = 0;
            for (TopoDS_Iterator wire(face); wire.More(); wire.Next(), ++at) {
                if (!wire.Value().IsSame(outer) && IsOpen(wire.Value(), face, beside)) {
                    own.holes.insert(at);
                }
            }
            if (spec.outline) {
                if (!IsOpen(outer, face, beside)) {
                    return Out::Failure(attached);
                }
                own.outline = true;
            }
        }
        for (const int index : spec.edges) {
            if (index < 0 || index >= edges.Extent() || !beside.Contains(edges(index + 1))) {
                return Out::Failure("An edge is missing");
            }
            const TopoDS_Shape& edge = edges(index + 1);
            const TopoDS_Face face = TopoDS::Face(beside.FindFromKey(edge).First().Oriented(TopAbs_FORWARD));
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            int at = 0;
            for (TopoDS_Iterator wire(face); wire.More(); wire.Next(), ++at) {
                if (!SubShapes(wire.Value(), TopAbs_EDGE).Contains(edge)) {
                    continue;
                }
                if (!IsOpen(wire.Value(), face, beside)) {
                    return Out::Failure(attached);
                }
                Opened& own = opened[faces.FindIndex(face)];
                if (wire.Value().IsSame(outer)) {
                    own.outline = true;
                } else {
                    own.holes.insert(at);
                }
            }
        }
        if (opened.empty()) {
            return Out::Failure("Select a face, or an edge of the opening");
        }
        const Handle(BRepTools_ReShape) change = new BRepTools_ReShape;
        for (const auto& [index, own] : opened) {
            if (own.holes.empty() && !own.outline) {
                continue;
            }
            const TopoDS_Face face = TopoDS::Face(faces(index));
            const TopoDS_Shape whole = Restored(face, own);
            if (whole.IsNull()) {
                return Out::Failure("The surface has no end of its own, so its outline cannot be restored");
            }
            change->Replace(face, whole);
        }
        const auto area = KernelAdapter::ComputeSurfaceArea(WrapShape(body));
        const double before = area ? area.value : 0.0;
        const TopoDS_Shape result = change->Apply(body);
        const auto after = KernelAdapter::ComputeSurfaceArea(WrapShape(result));
        if (!after || after.value < before + 1.0e-6) {
            return Out::Failure(spec.outline ? "Nothing is cut away from this face"
                                             : "This face has no opening. Its outline can be restored, too");
        }
        if (!BRepCheck_Analyzer(result, true).IsValid()) {
            return Out::Failure("The trim could not be undone");
        }
        return Out::Success(WrapShape(result));
    });
}

Result<std::vector<Shape>> Unstitch(const Shape& body, const std::vector<int>& faces, bool each) {
    using Parts = Result<std::vector<Shape>>;
    return Guarded("The body could not be taken apart", [&]() -> Parts {
        const TopoDS_Shape& whole = UnwrapShape(body);
        const ShapeMap all = SubShapes(whole, TopAbs_FACE);
        std::vector<TopoDS_Shape> chosen;
        std::vector<TopoDS_Shape> rest;
        for (int i = 0; i < all.Extent(); ++i) {
            (std::ranges::find(faces, i) != faces.end() ? chosen : rest).push_back(all(i + 1));
        }
        if (chosen.empty() || std::ranges::any_of(faces, [&](int i) { return i < 0 || i >= all.Extent(); })) {
            return Parts::Failure(faces.empty() ? "Select at least one face" : "A face is missing");
        }
        auto parts = Groups(rest, false);
        for (auto& part : Groups(chosen, each)) {
            parts.push_back(std::move(part));
        }
        if (parts.size() < 2 && !HasSolid(whole)) {
            return Parts::Failure(all.Extent() < 2 ? "This surface has only one face"
                                                   : "These faces are the whole surface. Let each one be on its own");
        }
        std::vector<Shape> out;
        for (const auto& part : parts) {
            out.push_back(WrapShape(part));
        }
        return Parts::Success(std::move(out));
    });
}

Result<Shape> TurnOver(const Shape& surface) {
    const TopoDS_Shape& body = UnwrapShape(surface);
    if (body.IsNull() || HasSolid(body)) {
        return Out::Failure("Only surfaces have a front that can be turned over");
    }
    return Out::Success(WrapShape(body.Reversed()));
}

} // namespace spark3d::kernel
