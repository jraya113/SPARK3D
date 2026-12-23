#include "spark3d/kernel/edit_faces.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepLib.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomAPI_IntSS.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomProjLib.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_Curve.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_Surface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Trsf.hxx>
#include <math_Gauss.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>

namespace spark3d::kernel {

namespace {

constexpr double kExact = 1.0e-7;
constexpr double kSmoothAngle = 1.0e-3;

constexpr const char* kTooFar = "The faces cannot move that far, because another face would vanish or be in the way";
constexpr const char* kNotAlong = "A face that goes on smoothly from these cannot follow them. Select it as well, or move them another way";

using SurfaceHandle = occ::handle<Geom_Surface>;
using CurveHandle = occ::handle<Geom_Curve>;
using FlatCurveHandle = occ::handle<Geom2d_Curve>;

/// Told to the user as it is.
struct Refused {
    const char* why;
};

gp_Trsf TrsfOf(const FaceMotion& motion) {
    gp_Trsf turn;
    if (std::abs(motion.angleDegrees) > 1.0e-12) {
        turn.SetRotation(gp_Ax1(ToPoint(motion.axis.origin), ToDirection(motion.axis.direction)), motion.angleDegrees * std::numbers::pi / 180.0);
    }
    gp_Trsf shift;
    shift.SetTranslation(ToVector(motion.shift));
    return shift * turn;
}

SurfaceHandle Untrimmed(SurfaceHandle surface) {
    while (const auto trimmed = occ::down_cast<Geom_RectangularTrimmedSurface>(surface)) {
        surface = trimmed->BasisSurface();
    }
    return surface;
}

/// Where a surface is closest to a point, and which way it faces there.
struct Foot {
    gp_Pnt at;
    gp_Vec normal; // Of the surface, not of the face. Null at the tip of a cone
    gp_Vec alongU;
};

Foot FootOn(const SurfaceHandle& surface, const gp_Pnt& point) {
    ShapeAnalysis_Surface finder(surface);
    const gp_Pnt2d uv = finder.ValueOfUV(point, 1.0e-9);
    Foot out;
    gp_Vec alongV;
    surface->D1(uv.X(), uv.Y(), out.at, out.alongU, alongV);
    out.normal = out.alongU.Crossed(alongV);
    if (out.normal.Magnitude() > 1.0e-12) {
        out.normal.Normalize();
    } else {
        out.normal = {};
    }
    return out;
}

/// A condition on a small shift: its part along `normal` is `distance`.
struct Limit {
    gp_Vec normal;
    double distance = 0.0;
};

/// The smallest shift that meets all limits, or comes closest to it.
gp_Vec SmallestShift(const std::vector<Limit>& limits) {
    gp_Mat sum;
    gp_XYZ right;
    for (const auto& limit : limits) {
        const gp_XYZ n = limit.normal.XYZ();
        for (int i = 1; i <= 3; ++i) {
            for (int j = 1; j <= 3; ++j) {
                sum(i, j) += n.Coord(i) * n.Coord(j);
            }
        }
        right += n * limit.distance;
    }
    // A little weight on the shift itself picks the smallest one where the limits leave a choice. Repeating
    // the step takes its influence away again.
    constexpr double kWeight = 1.0e-6;
    gp_Mat weighted = sum;
    for (int i = 1; i <= 3; ++i) {
        weighted(i, i) += kWeight;
    }
    weighted.Invert();
    gp_XYZ shift;
    for (int round = 0; round < 4; ++round) {
        gp_XYZ rest = right - shift.Multiplied(sum);
        shift += rest.Multiplied(weighted);
    }
    return gp_Vec(shift);
}

struct Patch {
    TopoDS_Face face;
    SurfaceHandle old;
    SurfaceHandle now;
    std::optional<gp_Trsf> moved; // For one that keeps its shape. Without a value it changed its size.
    gp_Trsf before;               // Of one that changed its size: how it moved before
    double grown = 0.0;           // Towards the outside
    bool changed = false;
    bool follows = false; // It was not asked to move, but goes along
};

class Mover {
public:
    Mover(const TopoDS_Shape& body, std::span<const FaceMotion> motions)
        : body_(body), faces_(SubShapes(body, TopAbs_FACE)), edges_(SubShapes(body, TopAbs_EDGE)), corners_(SubShapes(body, TopAbs_VERTEX)) {
        ReadParts();
        for (const auto& motion : motions) {
            Start(motion);
        }
        FollowAlong();
    }

    TopoDS_Shape Run() {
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

private:
    [[nodiscard]] Patch& At(int face) { return patches_[static_cast<std::size_t>(face)]; }

    void ReadParts() {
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

    [[nodiscard]] TopoDS_Edge EdgeAt(int i) const { return TopoDS::Edge(edges_.FindKey(i)); }
    [[nodiscard]] const std::vector<int>& FacesAt(int edge) const { return facesOfEdge_[static_cast<std::size_t>(edge - 1)]; }
    [[nodiscard]] bool IsSeam(int edge) const { return FacesAt(edge).size() == 2 && FacesAt(edge)[0] == FacesAt(edge)[1]; }

    /// +1 when the surface points out of the body, or else -1.
    [[nodiscard]] static double SideOf(const Patch& patch) { return patch.face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0; }

    void Start(const FaceMotion& motion) {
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

    static void Move(Patch& patch, const gp_Trsf& by) {
        patch.now = occ::down_cast<Geom_Surface>(patch.old->Transformed(by));
        patch.moved = by;
        patch.before = by;
        patch.changed = true;
    }

    /// Puts the surface of a face `by` further out.
    static void Grow(Patch& patch, double by) {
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

    [[nodiscard]] bool IsSmooth(int edge) const {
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

    /// Faces beside the moved ones that must go along: fillets, and the chamfer of a hole that changes size.
    void FollowAlong() {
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

    /// Two faces that touch smoothly, or a face and a place that is given: both go equally far along `normal`.
    struct Tie {
        int a = -1;
        int b = -1; // -1 for a given distance
        gp_Vec normal;
        double distance = 0.0;
    };

    /// One tie at each of three places of an edge, because one alone would not hold a round face.
    void AddTies(std::vector<Tie>& ties, int edge, int neighbor, int a, int b) const {
        for (const double at : {0.1, 0.5, 0.9}) {
            const Limit limit = LimitAt(edge, neighbor, at);
            ties.push_back({a, b, limit.normal, limit.distance});
        }
    }

    /// Of two neighbors, only one moves, and neither is a fillet. It has to slide along the other.
    void CheckTie(int edge, int a, int b) const {
        for (const double at : {0.1, 0.5, 0.9}) {
            if (std::abs(LimitAt(edge, a, at).distance - LimitAt(edge, b, at).distance) > 1.0e-6) {
                throw Refused{kNotAlong};
            }
        }
    }

    static std::vector<gp_Vec> SolveTies(const std::vector<Tie>& ties, int count) {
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

    /// The cone at the end of a hole keeps its width when the hole gets wider.
    void TakeChamfer(int face, int from) {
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

    /// How far a neighbor went at an edge, along the direction in which it faces there.
    [[nodiscard]] Limit LimitAt(int edge, int neighbor, double at = 0.5) const {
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

    void WidenRing(int face, const std::vector<std::pair<int, int>>& neighbors) {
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

    /// The middle of the edge or corner after the faces there have moved, near where they would take it.
    [[nodiscard]] gp_Pnt Guess(const gp_Pnt& at, const std::set<int>& faces) const {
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

    /// The point on all of these surfaces, coming from `point`. On a seam, it stays where the surface starts.
    [[nodiscard]] std::optional<gp_Pnt> Settle(gp_Pnt point, const std::set<int>& faces, int seamOf = -1,
                                               const std::vector<CurveHandle>& lines = {}) const {
        for (int round = 0; round < 60; ++round) {
            std::vector<Limit> limits;
            double worst = 0.0;
            for (const int i : faces) {
                const auto& surface = patches_[static_cast<std::size_t>(i)].now;
                const Foot foot = FootOn(surface, point);
                const gp_Vec to(point, foot.at);
                worst = std::max(worst, to.Magnitude());
                gp_Vec normal = foot.normal;
                if (normal.Magnitude() < 0.5) {
                    normal = to.Magnitude() > kExact ? to.Normalized() : gp_Vec(0, 0, 1);
                }
                limits.push_back({normal, to.Dot(normal)});
                if (i == seamOf) {
                    double u1 = 0.0;
                    double u2 = 0.0;
                    double v1 = 0.0;
                    double v2 = 0.0;
                    surface->Bounds(u1, u2, v1, v2);
                    ShapeAnalysis_Surface finder(surface);
                    gp_Pnt start;
                    gp_Vec across;
                    gp_Vec along;
                    surface->D1(u1, finder.ValueOfUV(point, 1.0e-9).Y(), start, across, along);
                    if (across.Magnitude() > 1.0e-12) {
                        across.Normalize();
                        const double off = gp_Vec(point, start).Dot(across);
                        worst = std::max(worst, std::abs(off));
                        limits.push_back({across, off});
                    }
                }
            }
            // Two smooth surfaces touch along a line, which says more than the surfaces do.
            for (const auto& line : lines) {
                const GeomAPI_ProjectPointOnCurve foot(point, line);
                if (foot.NbPoints() == 0) {
                    continue;
                }
                gp_Pnt at;
                gp_Vec along;
                line->D1(foot.LowerDistanceParameter(), at, along);
                const gp_Ax2 across(at, gp_Dir(along));
                const gp_Vec to(point, at);
                worst = std::max(worst, to.Magnitude());
                for (const gp_Dir& way : {across.XDirection(), across.YDirection()}) {
                    limits.push_back({gp_Vec(way), to.Dot(gp_Vec(way))});
                }
            }
            if (worst < 1.0e-9) {
                return point;
            }
            point.Translate(SmallestShift(limits));
        }
        double left = 0.0;
        for (const int i : faces) {
            left = std::max(left, point.Distance(FootOn(patches_[static_cast<std::size_t>(i)].now, point).at));
        }
        return left < 1.0e-6 ? std::optional(point) : std::nullopt;
    }

    void PlaceCorners() {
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

    /// The line on a surface that a straight line in its flat image stands for.
    static CurveHandle OnSurface(const SurfaceHandle& surface, FlatCurveHandle flat) {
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

    [[nodiscard]] CurveHandle NewCurve(int index, const CurveHandle& old, double first, double last) const {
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
            const Patch& fillet = flatA != flatB ? (flatA ? b : a) : a.follows || (a.changed && !b.follows) ? a : b;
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

    TopoDS_Edge NewEdge(int index) {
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
        builder_.MakeEdge(out, now, tolerance);
        addCorners();
        builder_.Range(out, from, to);
        for (const int face : std::set<int>(at.begin(), at.end())) {
            PutOn(out, old, At(face), now, from, to, tolerance, IsSeam(index));
        }
        return out;
    }

    [[nodiscard]] bool SamePlace(const TopoDS_Vertex& corner) const {
        return corner.IsNull() || BRep_Tool::Pnt(corner).Distance(points_[static_cast<std::size_t>(corners_.FindIndex(corner) - 1)]) < 1.0e-12;
    }

    /// The flat image of the edge on a face.
    void PutOn(TopoDS_Edge& edge, const TopoDS_Edge& old, const Patch& patch, const CurveHandle& curve, double from, double to, double tolerance,
               bool seam) const {
        if (occ::down_cast<Geom_Plane>(patch.now)) {
            return; // Not needed on a plane
        }
        const TopoDS_Face forward = TopoDS::Face(patch.face.Oriented(TopAbs_FORWARD)); // Tells the two sides of a seam apart
        const auto image = [&](const TopoDS_Edge& side) {
            double first = 0.0;
            double last = 0.0;
            const FlatCurveHandle before = BRep_Tool::CurveOnSurface(side, forward, first, last);
            double off = tolerance;
            FlatCurveHandle flat = GeomProjLib::Curve2d(curve, from, to, patch.now, off);
            if (flat.IsNull() || before.IsNull()) {
                throw Refused{kTooFar};
            }
            // The image may lie one turn away from where the outline of the face is.
            const gp_Pnt2d was = before->Value(0.5 * (first + last));
            const gp_Pnt2d is = flat->Value(0.5 * (from + to));
            gp_Vec2d by;
            if (patch.now->IsUPeriodic()) {
                by.SetX(patch.now->UPeriod() * std::round((was.X() - is.X()) / patch.now->UPeriod()));
            }
            if (patch.now->IsVPeriodic()) {
                by.SetY(patch.now->VPeriod() * std::round((was.Y() - is.Y()) / patch.now->VPeriod()));
            }
            if (by.Magnitude() > 1.0e-9) {
                flat = occ::down_cast<Geom2d_Curve>(flat->Translated(by));
            }
            return flat;
        };
        if (seam) {
            builder_.UpdateEdge(edge, image(old), image(TopoDS::Edge(old.Reversed())), patch.now, TopLoc_Location(), tolerance);
        } else {
            TopoDS_Edge here = old;
            for (TopExp_Explorer at(forward, TopAbs_EDGE); at.More(); at.Next()) {
                if (at.Current().IsSame(old)) {
                    here = TopoDS::Edge(at.Current()); // Two faces on one surface have their images on either side of the edge.
                    break;
                }
            }
            builder_.UpdateEdge(edge, image(here), patch.now, TopLoc_Location(), tolerance);
        }
    }

    /// The same solid, shell, face or outline with the new edges.
    TopoDS_Shape Copied(const TopoDS_Shape& old) {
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

    /// No face may run into one that was not beside it before.
    void CheckCollisions(const TopoDS_Shape& out) {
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

    TopoDS_Shape body_;
    ShapeMap faces_;
    ShapeMap edges_;
    ShapeMap corners_;
    std::vector<Patch> patches_;
    std::vector<std::vector<int>> facesOfEdge_;
    std::vector<std::set<int>> facesOfCorner_;
    std::map<int, CurveHandle> contacts_; // Where fillets begin
    BRep_Builder builder_;
    std::vector<TopoDS_Vertex> newCorners_;
    std::vector<gp_Pnt> points_;
    std::vector<TopoDS_Edge> newEdges_;
    std::map<int, TopoDS_Shape> copies_;
};

void KeepNames(const TopoDS_Shape& body, TopologyHistory* history) {
    if (history == nullptr) {
        return;
    }
    *history = {};
    for (const auto& [type, names] : {std::pair{TopAbs_FACE, &history->faces}, std::pair{TopAbs_EDGE, &history->edges}}) {
        for (int i = 0; i < SubShapes(body, type).Extent(); ++i) {
            names->push_back({i}); // The new body has the same faces and edges in the same order.
        }
    }
}

} // namespace

Result<Shape> MoveFaces(const Shape& body, std::span<const FaceMotion> motions, TopologyHistory* history) {
    if (!body || motions.empty()) {
        return Result<Shape>::Failure("Select the faces to move");
    }
    try {
        const TopoDS_Shape& old = UnwrapShape(body);
        const TopoDS_Shape moved = Mover(old, motions).Run();
        if (moved.IsNull() || !BRepCheck_Analyzer(moved, true).IsValid()) {
            return Result<Shape>::Failure(kTooFar);
        }
        const auto out = WrapShape(moved);
        const auto volume = KernelAdapter::ComputeVolume(out);
        if (!volume || volume.value <= 0.0) {
            return Result<Shape>::Failure(kTooFar);
        }
        KeepNames(old, history);
        return Result<Shape>::Success(out);
    } catch (const Refused& refused) {
        return Result<Shape>::Failure(refused.why);
    } catch (const Standard_Failure&) {
        return Result<Shape>::Failure(kTooFar);
    }
}

Result<Shape> CopyFaces(const Shape& body, const std::vector<int>& faces, std::span<const FaceMotion> places, bool keep, TopologyHistory* history) {
    if (!body || faces.empty() || places.empty()) {
        return Result<Shape>::Failure("Select the faces of a hole, a pocket or a boss");
    }
    return Guarded("The faces cannot be put there", [&]() -> Result<Shape> {
        // Without the faces, the body closes over them. What it gains or loses there is the thing to copy.
        TopologyHistory closing;
        const auto closed = KernelAdapter::DeleteFaceAndHeal(body, faces, &closing);
        if (!closed) {
            return Result<Shape>::Failure("The body cannot close where these faces were. Select all faces of the hole, pocket or boss");
        }
        const auto hollow = KernelAdapter::Boolean(closed.value, body, BooleanOp::Cut);
        const auto raised = KernelAdapter::Boolean(body, closed.value, BooleanOp::Cut);
        const auto holds = [](const Result<Shape>& part) {
            const auto volume = part ? KernelAdapter::ComputeVolume(part.value) : Result<double>::Failure("");
            return volume && volume.value > 1.0e-6;
        };
        if (!holds(hollow) && !holds(raised)) {
            return Result<Shape>::Failure("These faces neither make a hole nor stand out from the body");
        }
        TopologyHistory steps;
        const auto join = [&](const TopologyHistory& next) {
            for (auto* names : {&steps.faces, &steps.edges}) {
                const auto& following = names == &steps.faces ? next.faces : next.edges;
                for (auto& images : *names) {
                    std::set<int> now;
                    for (const int image : images) {
                        if (image >= 0 && static_cast<std::size_t>(image) < following.size()) {
                            now.insert(following[static_cast<std::size_t>(image)].begin(), following[static_cast<std::size_t>(image)].end());
                        }
                    }
                    images.assign(now.begin(), now.end());
                }
            }
        };
        Shape now = keep ? body : closed.value;
        if (keep) {
            KeepNames(UnwrapShape(body), &steps);
        } else {
            steps = closing;
        }
        for (const auto& place : places) {
            const gp_Trsf by = TrsfOf(place);
            for (const bool fills : {true, false}) {
                const auto& part = fills ? raised : hollow;
                if (!holds(part)) {
                    continue;
                }
                const Shape copy = WrapShape(BRepBuilderAPI_Transform(UnwrapShape(part.value), by, true).Shape());
                TopologyHistory step;
                auto next = KernelAdapter::Boolean(now, copy, fills ? BooleanOp::Fuse : BooleanOp::Cut, &step);
                if (!next) {
                    return next;
                }
                now = next.value;
                join(step);
            }
        }
        if (history != nullptr) {
            *history = std::move(steps);
        }
        return Checked(UnwrapShape(now), "The faces cannot be put there");
    });
}

} // namespace spark3d::kernel
