#include "face_mover.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <Bnd_Box.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomAPI_IntSS.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <utility>
#include <vector>

// The corners and edges between moved faces.
namespace spark3d::kernel::face_moves {

Limit Mover::LimitAt(int edge, int neighbor, double at) const {
    const BRepAdaptor_Curve curve(EdgeAt(edge));
    const gp_Pnt middle = curve.Value(curve.FirstParameter() + at * (curve.LastParameter() - curve.FirstParameter()));
    const Patch& patch = patches_[static_cast<std::size_t>(neighbor)];
    const Foot before = FootOn(patch.old, middle);
    if (!patch.changed) {
        return {before.normal, 0.0};
    }
    // From a point that lies still, along the old normal
    if (patch.moved && patch.moved->Form() == gp_Translation) {
        return {before.normal, gp_Vec(patch.moved->TranslationPart()).Dot(before.normal)};
    }
    if (patch.moved && patch.moved->Form() == gp_Identity) {
        return {before.normal, 0.0};
    }
    if (!patch.moved && patch.before.Form() != gp_Translation && patch.before.Form() != gp_Identity) {
        throw Refused{kNotAlong};
    }
    if (patch.moved) {
        throw Refused{"A face with rounded edges cannot turn. Delete the fillets first, or select them as well"};
    }
    return {before.normal, gp_Vec(patch.before.TranslationPart()).Dot(before.normal) + SideOf(patch) * patch.grown};
}

void Mover::WidenRing(int face, const std::vector<std::pair<int, int>>& neighbors) {
    Patch& patch = At(face);
    if (patch.changed) {
        return;
    }
    // The ring around a hole or a pin that changes its size gets wider with it.
    if (const auto ring = occ::down_cast<Geom_ToroidalSurface>(patch.old)) {
        double wider = 0.0;
        for (const auto& [neighbor, edge] : neighbors) {
            const Patch& wall = At(neighbor);
            if (const auto round = occ::down_cast<Geom_CylindricalSurface>(wall.old); round && wall.changed && !wall.moved) {
                wider = SideOf(wall) * (round->Position().Direct() ? 1.0 : -1.0) * wall.grown;
            }
        }
        if (wider != 0.0) {
            std::vector<Limit> along;
            for (const auto& [neighbor, edge] : neighbors) {
                if (At(neighbor).moved || !At(neighbor).changed) {
                    along.push_back(LimitAt(edge, neighbor));
                } else {
                    const gp_Vec shift(At(neighbor).before.TranslationPart());
                    const gp_Dir axis = ring->Axis().Direction();
                    gp_Vec side = shift - gp_Vec(axis) * shift.Dot(gp_Vec(axis));
                    const gp_Vec x(ring->Position().XDirection());
                    const gp_Vec y(ring->Position().YDirection());
                    along.push_back({x, side.Dot(x)});
                    along.push_back({y, side.Dot(y)});
                }
            }
            gp_Trsf shift;
            shift.SetTranslation(SmallestShift(along));
            Move(patch, shift);
            const auto copy = occ::down_cast<Geom_ToroidalSurface>(patch.now->Copy());
            if (copy->MajorRadius() + wider < 1.0e-4) {
                throw Refused{kTooFar};
            }
            copy->SetMajorRadius(copy->MajorRadius() + wider);
            patch.now = copy;
            patch.moved.reset();
            patch.follows = true;
        }
    }
}

gp_Pnt Mover::Guess(const gp_Pnt& at, const std::set<int>& faces) const {
    gp_XYZ sum;
    int count = 0;
    for (const int i : faces) {
        const Patch& patch = patches_[static_cast<std::size_t>(i)];
        if (patch.changed) {
            sum += at.Transformed(patch.moved ? *patch.moved : patch.before).XYZ();
            ++count;
        }
    }
    return count == 0 ? at : gp_Pnt(sum / count);
}

void Mover::PlaceCorners() {
    std::map<int, int> seamAt; // The face whose seam ends at a corner
    std::map<int, std::vector<CurveHandle>> linesAt; // Where fillets begin
    for (int i = 1; i <= edges_.Extent(); ++i) {
        for (TopoDS_Iterator at(EdgeAt(i)); at.More(); at.Next()) {
            const int corner = corners_.FindIndex(at.Value());
            if (IsSeam(i)) {
                seamAt[corner] = FacesAt(i)[0];
            } else {
                if (contacts_.contains(i)) {
                    linesAt[corner].push_back(contacts_.at(i));
                }
            }
        }
    }
    for (int i = 1; i <= corners_.Extent(); ++i) {
        const auto& faces = facesOfCorner_[static_cast<std::size_t>(i - 1)];
        const gp_Pnt old = BRep_Tool::Pnt(TopoDS::Vertex(corners_.FindKey(i)));
        gp_Pnt now = old;
        if (std::any_of(faces.begin(), faces.end(), [&](int f) { return At(f).changed; })) {
            const auto seam = seamAt.find(i);
            const auto settled = Settle(Guess(old, faces), faces, seam == seamAt.end() ? -1 : seam->second, linesAt[i]);
            if (!settled) {
                throw Refused{kTooFar};
            }
            now = *settled;
        }
        TopoDS_Vertex corner;
        builder_.MakeVertex(corner, now, std::max(kExact, std::min(1.0e-5, BRep_Tool::Tolerance(TopoDS::Vertex(corners_.FindKey(i))))));
        newCorners_.push_back(corner);
        points_.push_back(now);
    }
}

CurveHandle Mover::OnSurface(const SurfaceHandle& surface, FlatCurveHandle flat) {
    while (const auto trimmed = occ::down_cast<Geom2d_TrimmedCurve>(flat)) {
        flat = trimmed->BasisCurve();
    }
    const auto line = occ::down_cast<Geom2d_Line>(flat);
    if (line.IsNull()) {
        return {};
    }
    const gp_Dir2d along = line->Direction();
    const gp_Pnt2d at = line->Location();
    if (std::abs(along.X()) < 1.0e-9) {
        return surface->UIso(at.X());
    }
    return std::abs(along.Y()) < 1.0e-9 ? surface->VIso(at.Y()) : CurveHandle();
}

CurveHandle Mover::NewCurve(int index, const CurveHandle& old, double first, double last) const {
    const TopoDS_Edge edge = EdgeAt(index);
    const auto& at = FacesAt(index);
    const Patch& a = patches_[static_cast<std::size_t>(at.front())];
    const Patch& b = patches_[static_cast<std::size_t>(at.back())];
    if (!a.changed && !b.changed) {
        return old;
    }
    const auto sameMove = [](const gp_Trsf& x, const gp_Trsf& y) {
        for (int row = 1; row <= 3; ++row) {
            for (int column = 1; column <= 4; ++column) {
                if (std::abs(x.Value(row, column) - y.Value(row, column)) > 1.0e-9) {
                    return false;
                }
            }
        }
        return true;
    };
    if (a.moved && b.moved && sameMove(*a.moved, *b.moved)) {
        return occ::down_cast<Geom_Curve>(old->Transformed(*a.moved));
    }
    const auto onPatch = [&](const Patch& patch) {
        double from = 0.0;
        double to = 0.0;
        return OnSurface(patch.now, BRep_Tool::CurveOnSurface(edge, patch.face, from, to));
    };
    if (IsSeam(index)) {
        return onPatch(a);
    }
    if (IsSmooth(index)) {
        // The line where a round face begins stays in its place on that face.
        const bool flatA = !occ::down_cast<Geom_Plane>(a.old).IsNull();
        const bool flatB = !occ::down_cast<Geom_Plane>(b.old).IsNull();
        const Patch& fillet = flatA != flatB ? (flatA ? b : a) : a.follows || (a.changed && !b.follows) ? a
                                                                                                        : b;
        if (fillet.moved) {
            return occ::down_cast<Geom_Curve>(old->Transformed(*fillet.moved));
        }
        return onPatch(fillet);
    }
    const std::set<int> both(at.begin(), at.end());
    const auto middle = Settle(Guess(old->Value(0.5 * (first + last)), both), both);
    if (!middle) {
        throw Refused{kTooFar};
    }
    const GeomAPI_IntSS cut(a.now, b.now, kExact);
    CurveHandle best;
    double nearest = 1.0e-4;
    for (int i = 1; cut.IsDone() && i <= cut.NbLines(); ++i) {
        const GeomAPI_ProjectPointOnCurve foot(*middle, cut.Line(i));
        if (foot.NbPoints() > 0 && foot.LowerDistance() < nearest) {
            nearest = foot.LowerDistance();
            best = cut.Line(i);
        }
    }
    if (best.IsNull()) {
        throw Refused{kTooFar};
    }
    while (const auto trimmed = occ::down_cast<Geom_TrimmedCurve>(best)) {
        best = trimmed->BasisCurve();
    }
    return best;
}

void Mover::FindEnds(const CurveHandle& curve, double first, double last, const std::vector<int>& at, CurveHandle& now,
                     const TopoDS_Vertex& start, const TopoDS_Vertex& end, double& from, double& to) {
    // The new line may run the other way.
    gp_Pnt point;
    gp_Vec oldWay;
    curve->D1(0.5 * (first + last), point, oldWay);
    const std::set<int> both(at.begin(), at.end());
    const auto parameter = [&](const gp_Pnt& p) {
        const GeomAPI_ProjectPointOnCurve foot(p, now);
        // The ends of a line that is not closed count as well.
        double best = foot.NbPoints() > 0 ? foot.LowerDistanceParameter() : now->FirstParameter();
        double distance = foot.NbPoints() > 0 ? foot.LowerDistance() : Precision::Infinite();
        for (const double tip : {now->FirstParameter(), now->LastParameter()}) {
            if (!Precision::IsInfinite(tip) && now->Value(tip).Distance(p) < distance) {
                distance = now->Value(tip).Distance(p);
                best = tip;
            }
        }
        if (distance > 1.0e-4) {
            throw Refused{kTooFar};
        }
        return best;
    };
    const gp_Pnt middle = Guess(point, both);
    gp_Vec newWay;
    const GeomAPI_ProjectPointOnCurve foot(middle, now);
    now->D1(foot.NbPoints() > 0 ? foot.LowerDistanceParameter() : 0.5 * (now->FirstParameter() + now->LastParameter()), point, newWay);
    const Patch& a = At(at.front());
    if (a.changed && !a.follows) {
        oldWay.Transform(a.moved ? *a.moved : a.before);
    }
    if (newWay.Dot(oldWay) < 0.0) {
        now = now->Reversed();
    }
    const bool closed = !start.IsNull() && start.IsSame(end);
    from = start.IsNull() ? now->FirstParameter() : parameter(points_[static_cast<std::size_t>(corners_.FindIndex(start) - 1)]);
    if (closed || start.IsNull()) {
        to = now->IsPeriodic() ? from + now->Period() : now->LastParameter();
        if (!now->IsPeriodic()) {
            from = now->FirstParameter();
        }
    } else {
        to = parameter(points_[static_cast<std::size_t>(corners_.FindIndex(end) - 1)]);
        if (now->IsPeriodic()) {
            while (to <= from + 1.0e-9) {
                to += now->Period();
            }
            while (to - from > now->Period() + 1.0e-9) {
                to -= now->Period();
            }
            // An arc that all but vanishes and one that all but closes look alike here.
            if (const double was = curve->IsPeriodic() ? (last - first) / curve->Period() : 0.5;
                std::abs((to - from) / now->Period() - was) > 0.75) {
                throw Refused{kTooFar};
            }
        } else if (to - from < 1.0e-6) {
            throw Refused{kTooFar};
        }
    }
}

TopoDS_Edge Mover::NewEdge(int index) {
    const TopoDS_Edge old = TopoDS::Edge(EdgeAt(index).Oriented(TopAbs_FORWARD));
    double first = 0.0;
    double last = 0.0;
    const CurveHandle curve = BRep_Tool::Curve(old, first, last);
    const TopoDS_Vertex start = TopExp::FirstVertex(old);
    const TopoDS_Vertex end = TopExp::LastVertex(old);
    TopoDS_Edge out;
    const auto addCorners = [&] {
        for (const auto& [corner, orientation] : {std::pair{start, TopAbs_FORWARD}, std::pair{end, TopAbs_REVERSED}}) {
            if (!corner.IsNull()) {
                builder_.Add(out, newCorners_[static_cast<std::size_t>(corners_.FindIndex(corner) - 1)].Oriented(orientation));
            }
        }
    };
    const double tolerance = std::max(kExact, std::min(1.0e-5, BRep_Tool::Tolerance(old)));
    const auto& at = FacesAt(index);
    if (at.empty()) {
        throw Refused{"This body has edges without a face"};
    }
    if (curve.IsNull() || BRep_Tool::Degenerated(old)) { // The tip of a cone or the pole of a ball
        const Patch& patch = At(at.front());
        if (patch.grown != 0.0 && !occ::down_cast<Geom_SphericalSurface>(patch.old)) {
            throw Refused{"A cone with a tip cannot grow. Move it instead"};
        }
        builder_.MakeEdge(out);
        builder_.Degenerated(out, true);
        const FlatCurveHandle flat = BRep_Tool::CurveOnSurface(old, patch.face, first, last);
        builder_.UpdateEdge(out, flat, patch.now, TopLoc_Location(), tolerance);
        addCorners();
        builder_.Range(out, first, last);
        return out;
    }
    CurveHandle now = NewCurve(index, curve, first, last);
    if (now.IsNull()) {
        throw Refused{kTooFar};
    }
    double from = first;
    double to = last;
    if (now != curve || start.IsNull() || !SamePlace(start) || !SamePlace(end)) {
        FindEnds(curve, first, last, at, now, start, end, from, to);
    }
    builder_.MakeEdge(out, now, tolerance);
    addCorners();
    builder_.Range(out, from, to);
    for (const int face : std::set<int>(at.begin(), at.end())) {
        PutOn(out, old, At(face), now, from, to, tolerance, IsSeam(index));
    }
    return out;
}

TopoDS_Shape Mover::Copied(const TopoDS_Shape& old) {
    if (old.ShapeType() == TopAbs_EDGE) {
        return newEdges_[static_cast<std::size_t>(edges_.FindIndex(old) - 1)].Oriented(old.Orientation());
    }
    const auto known = copies_.find(faces_.FindIndex(old));
    if (old.ShapeType() == TopAbs_FACE && known != copies_.end()) {
        return known->second.Oriented(old.Orientation());
    }
    TopoDS_Shape out;
    const TopoDS_Shape forward = old.Oriented(TopAbs_FORWARD);
    switch (old.ShapeType()) {
    case TopAbs_FACE: {
        TopoDS_Face face;
        builder_.MakeFace(face, At(faces_.FindIndex(old) - 1).now, std::max(kExact, std::min(1.0e-5, BRep_Tool::Tolerance(TopoDS::Face(old)))));
        out = face;
        break;
    }
    case TopAbs_WIRE: {
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        out = wire;
        break;
    }
    case TopAbs_SHELL: {
        TopoDS_Shell shell;
        builder_.MakeShell(shell);
        out = shell;
        break;
    }
    case TopAbs_SOLID: {
        TopoDS_Solid solid;
        builder_.MakeSolid(solid);
        out = solid;
        break;
    }
    default: {
        TopoDS_Compound all;
        builder_.MakeCompound(all);
        out = all;
        break;
    }
    }
    for (TopoDS_Iterator at(forward); at.More(); at.Next()) {
        if (at.Value().ShapeType() != TopAbs_VERTEX) {
            builder_.Add(out, Copied(at.Value()));
        }
    }
    out.Closed(old.Closed());
    if (old.ShapeType() == TopAbs_FACE) {
        copies_[faces_.FindIndex(old)] = out;
    }
    return out.Oriented(old.Orientation());
}

void Mover::CheckCollisions(const TopoDS_Shape& out) {
    const ShapeMap now = SubShapes(out, TopAbs_FACE);
    std::vector<Bnd_Box> boxes(static_cast<std::size_t>(now.Extent()));
    std::set<int> touched;
    for (int i = 0; i < now.Extent(); ++i) {
        BRepBndLib::Add(now.FindKey(i + 1), boxes[static_cast<std::size_t>(i)], false);
        if (patches_[static_cast<std::size_t>(i)].changed) {
            touched.insert(i);
        }
    }
    std::set<std::pair<int, int>> beside;
    for (const auto& faces : facesOfCorner_) {
        for (const int a : faces) {
            for (const int b : faces) {
                beside.insert({a, b});
            }
        }
    }
    // A face beside a moved one grows, and can run into something as well.
    for (const auto& [a, b] : beside) {
        if (At(a).changed) {
            touched.insert(b);
        }
    }
    for (const int a : touched) {
        for (int b = 0; b < now.Extent(); ++b) {
            if (b == a || beside.contains({a, b}) || (b < a && touched.contains(b)) ||
                boxes[static_cast<std::size_t>(a)].IsOut(boxes[static_cast<std::size_t>(b)])) {
                continue;
            }
            const BRepExtrema_DistShapeShape gap(now.FindKey(a + 1), now.FindKey(b + 1));
            if (gap.IsDone() && gap.Value() < 1.0e-6) {
                throw Refused{kTooFar};
            }
        }
    }
}

} // namespace spark3d::kernel::face_moves
