#include "face_mover.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepLib.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <TopExp_Explorer.hxx>
#include <math_Gauss.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

// Which faces move along, and how far.
namespace spark3d::kernel::face_moves {

namespace {

constexpr double kSmoothAngle = 1.0e-3;

SurfaceHandle Untrimmed(SurfaceHandle surface) {
    while (const auto trimmed = occ::down_cast<Geom_RectangularTrimmedSurface>(surface)) {
        surface = trimmed->BasisSurface();
    }
    return surface;
}

} // namespace

TopoDS_Shape Mover::Run() {
    for (int i = 1; i <= edges_.Extent(); ++i) {
        const auto& at = FacesAt(i);
        if (IsSmooth(i) && (At(at[0]).changed || At(at[1]).changed)) {
            double first = 0.0;
            double last = 0.0;
            const CurveHandle old = BRep_Tool::Curve(EdgeAt(i), first, last);
            if (const auto line = NewCurve(i, old, first, last)) {
                contacts_[i] = line;
            }
        }
    }
    PlaceCorners();
    for (int i = 1; i <= edges_.Extent(); ++i) {
        newEdges_.push_back(NewEdge(i));
    }
    TopoDS_Shape out = Copied(body_);
    BRepLib::SameParameter(out, 1.0e-6, true);
    BRepLib::UpdateTolerances(out, true);
    CheckCollisions(out);
    return out;
}

void Mover::ReadParts() {
    for (int i = 1; i <= faces_.Extent(); ++i) {
        Patch patch;
        patch.face = TopoDS::Face(faces_.FindKey(i));
        patch.old = Untrimmed(BRep_Tool::Surface(patch.face));
        patch.now = occ::down_cast<Geom_Surface>(patch.old->Copy()); // Each face its own, for the flat images of edges
        patch.moved = gp_Trsf();
        patches_.push_back(patch);
    }
    facesOfEdge_.resize(static_cast<std::size_t>(edges_.Extent()));
    facesOfCorner_.resize(static_cast<std::size_t>(corners_.Extent()));
    for (int i = 0; i < faces_.Extent(); ++i) {
        for (TopExp_Explorer at(faces_.FindKey(i + 1), TopAbs_EDGE); at.More(); at.Next()) {
            facesOfEdge_[static_cast<std::size_t>(edges_.FindIndex(at.Current()) - 1)].push_back(i); // Twice for a seam
        }
        for (TopExp_Explorer at(faces_.FindKey(i + 1), TopAbs_VERTEX); at.More(); at.Next()) {
            facesOfCorner_[static_cast<std::size_t>(corners_.FindIndex(at.Current()) - 1)].insert(i);
        }
    }
}

void Mover::Start(const FaceMotion& motion) {
    if (motion.face < 0 || motion.face >= faces_.Extent()) {
        throw Refused{"A face to move is not there any more"};
    }
    Patch& patch = At(motion.face);
    const gp_Trsf by = TrsfOf(motion);
    Move(patch, by);
    if (std::abs(motion.offset) > kExact) {
        Grow(patch, motion.offset);
    }
}

void Mover::Move(Patch& patch, const gp_Trsf& by) {
    patch.now = occ::down_cast<Geom_Surface>(patch.old->Transformed(by));
    patch.moved = by;
    patch.before = by;
    patch.changed = true;
}

void Mover::Grow(Patch& patch, double by) {
    const double side = SideOf(patch) * by;
    patch.grown = by;
    patch.changed = true;
    if (const auto plane = occ::down_cast<Geom_Plane>(patch.now)) {
        gp_Trsf shift;
        const gp_Pln at = plane->Pln();
        const gp_Vec normal = gp_Vec(at.XAxis().Direction()).Crossed(gp_Vec(at.YAxis().Direction()));
        shift.SetTranslation(normal * side);
        patch.now = occ::down_cast<Geom_Surface>(plane->Transformed(shift));
        patch.moved = shift * *patch.moved;
        patch.before = *patch.moved;
        return;
    }
    patch.moved.reset();
    // The surface of a round shape points away from its axis, unless its axes are left-handed.
    const auto radius = [&](double old, bool direct) {
        const double out = old + (direct ? side : -side);
        if (out < 1.0e-4) {
            throw Refused{kTooFar};
        }
        return out;
    };
    const auto copy = occ::down_cast<Geom_Surface>(patch.now->Copy());
    if (const auto cylinder = occ::down_cast<Geom_CylindricalSurface>(copy)) {
        cylinder->SetRadius(radius(cylinder->Radius(), cylinder->Position().Direct()));
    } else if (const auto ball = occ::down_cast<Geom_SphericalSurface>(copy)) {
        ball->SetRadius(radius(ball->Radius(), ball->Position().Direct()));
    } else if (const auto ring = occ::down_cast<Geom_ToroidalSurface>(copy)) {
        ring->SetMinorRadius(radius(ring->MinorRadius(), ring->Position().Direct()));
    } else if (const auto cone = occ::down_cast<Geom_ConicalSurface>(copy)) {
        const double out = cone->RefRadius() + (cone->Position().Direct() ? side : -side) / std::cos(cone->SemiAngle());
        if (out < 0.0) {
            throw Refused{kTooFar};
        }
        cone->SetRadius(out);
    } else {
        throw Refused{"Only flat and round faces can grow. Move this one instead"};
    }
    patch.now = copy;
}

bool Mover::IsSmooth(int edge) const {
    const auto& at = FacesAt(edge);
    if (at.size() != 2 || at[0] == at[1] || BRep_Tool::Degenerated(EdgeAt(edge))) {
        return false;
    }
    const BRepAdaptor_Curve curve(EdgeAt(edge));
    const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
    const auto normal = [&](int face) {
        const Patch& patch = patches_[static_cast<std::size_t>(face)];
        return FootOn(patch.old, middle).normal * SideOf(patch);
    };
    const gp_Vec a = normal(at[0]);
    const gp_Vec b = normal(at[1]);
    return a.Magnitude() > 0.5 && b.Magnitude() > 0.5 && a.Angle(b) < kSmoothAngle;
}

void Mover::FollowAlong() {
    std::map<int, std::vector<std::pair<int, int>>> smooth; // For each face, its smooth neighbors and the edges to them
    for (int i = 1; i <= edges_.Extent(); ++i) {
        if (IsSmooth(i)) {
            smooth[FacesAt(i)[0]].push_back({FacesAt(i)[1], i});
            smooth[FacesAt(i)[1]].push_back({FacesAt(i)[0], i});
        } else if (const auto& at = FacesAt(i); at.size() == 2 && at[0] != at[1]) {
            TakeChamfer(at[0], at[1]);
            TakeChamfer(at[1], at[0]);
        }
    }
    for (auto& [face, neighbors] : smooth) {
        WidenRing(face, neighbors);
    }
    // Fillets can hang together, so where each of them goes is found for all at once.
    std::map<int, int> row;
    std::vector<int> open;
    const auto take = [&](int face) {
        if (!At(face).changed && !occ::down_cast<Geom_Plane>(At(face).old) && row.try_emplace(face, static_cast<int>(row.size())).second) {
            open.push_back(face);
        }
    };
    for (const auto& [face, neighbors] : smooth) {
        for (const auto& neighbor : neighbors) {
            if (At(neighbor.first).changed) {
                take(face);
            }
        }
    }
    while (!open.empty()) {
        const int face = open.back();
        open.pop_back();
        for (const auto& neighbor : smooth[face]) {
            take(neighbor.first);
        }
    }
    // A flat face that stays must not have a neighbor that slides out of it.
    std::vector<Tie> ties;
    for (const auto& [face, neighbors] : smooth) {
        const auto own = row.find(face);
        for (const auto& [neighbor, edge] : neighbors) {
            const auto other = row.find(neighbor);
            if (own != row.end() && (other == row.end() || face < neighbor)) {
                AddTies(ties, edge, neighbor, own->second, other == row.end() ? -1 : other->second);
            } else if (own == row.end() && other == row.end() && face < neighbor && At(face).changed != At(neighbor).changed) {
                CheckTie(edge, face, neighbor);
            }
        }
    }
    if (row.empty()) {
        return;
    }
    const auto shifts = SolveTies(ties, static_cast<int>(row.size()));
    for (const auto& [face, index] : row) {
        const gp_Vec by = shifts[static_cast<std::size_t>(index)];
        if (by.Magnitude() > 1.0e-9) {
            gp_Trsf shift;
            shift.SetTranslation(by);
            Move(At(face), shift);
            At(face).follows = true;
        }
    }
}

void Mover::AddTies(std::vector<Tie>& ties, int edge, int neighbor, int a, int b) const {
    for (const double at : {0.1, 0.5, 0.9}) {
        const Limit limit = LimitAt(edge, neighbor, at);
        ties.push_back({a, b, limit.normal, limit.distance});
    }
}

void Mover::CheckTie(int edge, int a, int b) const {
    for (const double at : {0.1, 0.5, 0.9}) {
        if (std::abs(LimitAt(edge, a, at).distance - LimitAt(edge, b, at).distance) > 1.0e-6) {
            throw Refused{kNotAlong};
        }
    }
}

std::vector<gp_Vec> Mover::SolveTies(const std::vector<Tie>& ties, int count) {
    if (count > 400) {
        throw Refused{"Too many rounded faces hang together with these"};
    }
    const int size = 3 * count;
    math_Matrix sum(1, size, 1, size, 0.0);
    math_Vector right(1, size, 0.0);
    const auto terms = [](const Tie& tie) {
        std::vector<std::pair<int, double>> out;
        for (int i = 1; i <= 3; ++i) {
            out.emplace_back(3 * tie.a + i, tie.normal.Coord(i));
            if (tie.b >= 0) {
                out.emplace_back(3 * tie.b + i, -tie.normal.Coord(i));
            }
        }
        return out;
    };
    for (const auto& tie : ties) {
        const auto parts = terms(tie);
        for (const auto& [i, x] : parts) {
            right(i) += x * tie.distance;
            for (const auto& [j, y] : parts) {
                sum(i, j) += x * y;
            }
        }
    }
    // As in SmallestShift, a little weight picks the smallest shifts where the ties leave a choice.
    math_Matrix weighted = sum;
    for (int i = 1; i <= size; ++i) {
        weighted(i, i) += 1.0e-6;
    }
    const math_Gauss solver(weighted);
    if (!solver.IsDone()) {
        throw Refused{kNotAlong};
    }
    math_Vector found(1, size, 0.0);
    math_Vector step(1, size, 0.0);
    for (int round = 0; round < 6; ++round) {
        solver.Solve(right - sum * found, step);
        found += step;
    }
    for (const auto& tie : ties) {
        double off = -tie.distance;
        for (const auto& [i, x] : terms(tie)) {
            off += x * found(i);
        }
        if (std::abs(off) > 1.0e-6) {
            throw Refused{kNotAlong};
        }
    }
    std::vector<gp_Vec> out;
    for (int i = 0; i < count; ++i) {
        out.emplace_back(found(3 * i + 1), found(3 * i + 2), found(3 * i + 3));
    }
    return out;
}

void Mover::TakeChamfer(int face, int from) {
    Patch& cone = At(face);
    const Patch& wall = At(from);
    const auto shape = occ::down_cast<Geom_ConicalSurface>(cone.old);
    const auto round = occ::down_cast<Geom_CylindricalSurface>(wall.old);
    if (cone.changed || wall.moved || shape.IsNull() || round.IsNull() || !shape->Axis().IsParallel(round->Axis(), 1.0e-6) ||
        gp_Lin(round->Axis()).Distance(shape->Axis().Location()) > 1.0e-5) {
        return;
    }
    Move(cone, wall.before);
    const double wider = SideOf(wall) * (round->Position().Direct() ? 1.0 : -1.0) * wall.grown; // Change of the radius
    const auto copy = occ::down_cast<Geom_ConicalSurface>(cone.now->Copy());
    if (copy->RefRadius() + wider < 0.0) {
        throw Refused{kTooFar};
    }
    copy->SetRadius(copy->RefRadius() + wider);
    cone.now = copy;
    cone.moved.reset();
    cone.grown = wider;
    cone.follows = true;
}

} // namespace spark3d::kernel::face_moves
