#include "spark3d/kernel/weld_beads.hpp"

#include "solid_helpers.hpp"
#include "weld_borders.hpp"
#include "weld_sweep.hpp"

#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::kernel {

namespace {

using namespace weld;

struct Legs {
    double first = 0.0;
    double second = 0.0;
};

/// The weld that was asked for, and what the faces have room for.
struct Fillet : FilletBead {
    Legs most{1.0e9, 1.0e9};
};

Legs LegsAt(const Fillet& bead, const Station& station) {
    Legs legs{bead.firstLeg, bead.secondLeg > 0.0 ? bead.secondLeg : bead.firstLeg};
    if (bead.isThroat) {
        legs.first = bead.firstLeg / std::cos(0.5 * station.Angle());
        legs.second = legs.first;
    }
    return {std::min(legs.first, bead.most.first), std::min(legs.second, bead.most.second)};
}

/// The section of a fillet: from the root along both faces, and straight or round in between. `depth` moves the
/// root into the parts, for faces that are curved across the weld.
std::optional<Outline> FilletOutline(const Fillet& bead, const Seam& seam, double parameter, double depth) {
    const auto station = StationAt(seam, parameter);
    if (!station) {
        return std::nullopt;
    }
    const Legs legs = LegsAt(bead, *station);
    gp_Pnt one = station->root.Translated(station->first * (legs.first + seam.gap));
    gp_Pnt two = station->root.Translated(station->second * legs.second);
    gp_Pnt root = station->root;
    if (depth > 0.0) {
        one = OnSurface(seam.first, one);
        two = OnSurface(seam.second, two);
        root.Translate((station->first + station->second).Normalized() * -depth);
    }
    Outline out{{root, one, two}, {}, {{one, station->first.Crossed(station->along)}, {two, station->second.Crossed(station->along)}}};
    const gp_Vec face(one, two);
    // The face goes on into the parts, so that they cut it clearly.
    const double more = depth > 0.0 ? 0.5 * depth : 0.0;
    if (std::abs(bead.bulge) < 1.0e-6) {
        out.points[1].Translate(face.Normalized() * -more);
        out.points[2].Translate(face.Normalized() * more);
        return out;
    }
    gp_Vec outward = face.Crossed(station->along).Normalized();
    if (outward.Dot(station->first + station->second) < 0.0) {
        outward.Reverse();
    }
    const double half = 0.5 * face.Magnitude();
    const double radius = (half * half + bead.bulge * bead.bulge) / (2.0 * std::abs(bead.bulge));
    const double side = bead.bulge > 0.0 ? 1.0 : -1.0;
    const gp_Pnt top = gp_Pnt((one.XYZ() + two.XYZ()) * 0.5).Translated(outward * bead.bulge);
    const gp_Ax1 axis(top.Translated(outward * (-side * radius)), gp_Dir(face.Crossed(outward)));
    out.points[1].Rotate(axis, side * more / radius);
    out.points[2].Rotate(axis, -side * more / radius);
    out.points.insert(out.points.begin() + 2, top);
    out.arcs = {2};
    return out;
}

/// How far the ends of the legs are from the faces, which are flat across most welds.
double SagOf(const Fillet& bead, const Chain& chain) {
    double most = 0.0;
    for (const auto& seam : chain.seams) {
        for (const double share : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            if (const auto station = StationAt(seam, std::lerp(seam.from, seam.to, share))) {
                const Legs legs = LegsAt(bead, *station);
                const gp_Pnt one = station->root.Translated(station->first * (legs.first + seam.gap));
                const gp_Pnt two = station->root.Translated(station->second * legs.second);
                most = std::max({most, one.Distance(OnSurface(seam.first, one)), two.Distance(OnSurface(seam.second, two))});
            }
        }
    }
    return most;
}

/// How thick the parts are under the faces of a seam. It takes a moment, and is the same all along.
std::array<double, 2> ThicknessAt(const Seam& seam, const WeldFaces& first, const WeldFaces& second) {
    const auto under = [&](const TopoDS_Face& face) {
        double most = 0.0; // Only one of the parts has the face
        for (const auto* part : {&first, &second}) {
            const auto here = ThicknessUnder(part->body, face);
            most = here ? (most > 0.0 ? std::min(most, *here) : *here) : most;
        }
        return most;
    };
    return {under(seam.first), under(seam.second)};
}

Legs RoomAt(const Seam& seam, const Station& station, const Ground& ground, const Legs& wanted) {
    return {ground.WidthAt(0, station.root.Translated(station.first * seam.gap), station.first, wanted.first),
            ground.WidthAt(1, station.root, station.second, wanted.second)};
}

/// The widest that the faces are along the chain, up to the size of the weld. Where they are narrower in places, the
/// weld is cut at their edge.
Legs RoomFor(const Fillet& bead, const Chain& chain, const Ground& ground) {
    Legs most;
    for (const auto& seam : chain.seams) {
        for (const double share : {0.05, 0.25, 0.5, 0.75, 0.95}) {
            if (const auto station = StationAt(seam, std::lerp(seam.from, seam.to, share))) {
                const Legs legs = LegsAt(bead, *station);
                const Legs room = RoomAt(seam, *station, ground, legs);
                most = {std::max(most.first, room.first), std::max(most.second, room.second)};
            }
        }
    }
    return most;
}

bool IsLargerThan(const Fillet& bead, const Chain& chain, const Legs& room) {
    return std::any_of(chain.seams.begin(), chain.seams.end(), [&](const Seam& seam) {
        const auto station = StationAt(seam, 0.5 * (seam.from + seam.to));
        const Legs legs = station ? LegsAt(bead, *station) : Legs{};
        return legs.first > room.first + 0.01 || legs.second > room.second + 0.01;
    });
}

/// `edges` when the weld is cut at the edges of its faces.
std::optional<WeldSection> FilletSection(const Fillet& bead, const Seam& seam, double parameter, const std::array<double, 2>& thickness, const Ground* edges) {
    const auto station = StationAt(seam, parameter);
    if (!station) {
        return std::nullopt;
    }
    const Legs whole = LegsAt(bead, *station);
    const Legs legs = edges ? RoomAt(seam, *station, *edges, whole) : whole;
    constexpr double kLeast = 0.5; // Of a leg. A smaller end at a slanting edge counts as holding nothing
    if (legs.first < kLeast * whole.first || legs.second < kLeast * whole.second) {
        return std::nullopt;
    }
    const gp_Pnt one = station->root.Translated(station->first * (legs.first + seam.gap));
    const gp_Pnt two = station->root.Translated(station->second * legs.second);
    const gp_Vec face = gp_Vec(one, two).Normalized();
    const gp_Vec toOne(station->root, one);
    const gp_Vec throat = toOne - face * toOne.Dot(face);
    WeldSection out;
    out.root = ToVec3(station->root);
    out.throat = ToVec3(throat.Normalized());
    out.size = throat.Magnitude() + std::min(0.0, bead.bulge);
    const auto toe = [&](const TopoDS_Face& on, const gp_Pnt& at, const gp_Vec& away, double thick) {
        const auto normal = NormalAt(on, at);
        return WeldToe{ToVec3(at), ToVec3(away), normal ? ToVec3(*normal) : Vec3{}, thick};
    };
    out.toes = {toe(seam.first, one, station->first, thickness[0]), toe(seam.second, two, station->second, thickness[1])};
    return out;
}

std::vector<TopoDS_Shape> PartsOf(const WeldFaces& first, const WeldFaces& second) {
    std::vector<TopoDS_Shape> parts{UnwrapShape(first.body)};
    if (!UnwrapShape(second.body).IsSame(parts.front())) {
        parts.push_back(UnwrapShape(second.body));
    }
    return parts;
}

const char* ProblemOf(const FilletBead& bead) {
    if (!(bead.firstLeg > 0.0) || bead.secondLeg < 0.0) {
        return "The size of the weld must be larger than 0";
    }
    if (const char* problem = SpansProblem(bead.spans)) {
        return problem;
    }
    const double small = bead.secondLeg > 0.0 ? std::min(bead.firstLeg, bead.secondLeg) : bead.firstLeg;
    if (bead.bulge > 0.3 * small) {
        return "The face of the weld cannot stand out by more than 30 % of its size";
    }
    return bead.bulge < -0.2 * small ? "The face of the weld cannot be hollow by more than 20 % of its size" : nullptr;
}

/// More than the weld is across.
double SizeOf(const Fillet& bead, const Chain& piece) {
    double most = 0.0;
    for (const auto& seam : piece.seams) {
        if (const auto station = StationAt(seam, 0.5 * (seam.from + seam.to))) {
            const Legs legs = LegsAt(bead, *station);
            most = std::max(most, legs.first + legs.second + seam.gap);
        }
    }
    return 2.0 * most + std::abs(bead.bulge);
}

Result<Shape> FilletPiece(const Chain& piece, const Fillet& bead, double depth, const std::vector<TopoDS_Shape>& parts, const Ground& ground, bool& isCut) {
    const auto outlineAt = [&](const Seam& seam, double parameter) { return FilletOutline(bead, seam, parameter, depth); };
    TopoDS_Shape solid = Sweep(piece, outlineAt, bead.corner);
    if (!solid.IsNull()) {
        solid = OutsideOf(solid, parts, depth > 0.0);
    }
    if (!solid.IsNull()) {
        const TopoDS_Shape trimmed = ground.Trimmed(solid, SizeOf(bead, piece));
        isCut = !trimmed.IsSame(solid);
        solid = trimmed;
    }
    return Checked(solid, "The weld cannot follow these faces. A smaller size may work");
}

} // namespace

Result<WeldBead> MakeFilletBead(const WeldFaces& first, const WeldFaces& second, const FilletBead& wanted) {
    using Out = Result<WeldBead>;
    if (const char* problem = ProblemOf(wanted)) {
        return Out::Failure(problem);
    }
    if (first.body.IsNull() || second.body.IsNull() || first.faces.empty() || second.faces.empty()) {
        return Out::Failure("Select a face of each part");
    }
    return Guarded("The weld could not be made", [&]() -> Out {
        const auto corners = FindCorners(first, second, wanted);
        if (!corners) {
            return Out::Failure(corners.error);
        }
        Fillet bead{wanted, {}};
        if (corners.value.isSwapped && bead.secondLeg > 0.0) {
            std::swap(bead.firstLeg, bead.secondLeg);
        }
        const auto parts = PartsOf(first, second);
        WeldBead out;
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        out.isClosed = std::all_of(corners.value.chains.begin(), corners.value.chains.end(), [](const Chain& chain) { return chain.isClosed; });
        for (const auto* side : {&corners.value.chains, &corners.value.back}) {
            for (const auto& chain : *side) {
                const Ground ground(chain, parts);
                bead.most = {1.0e9, 1.0e9};
                const Legs room = RoomFor(bead, chain, ground);
                out.standsOver = out.standsOver || IsLargerThan(bead, chain, room);
                bead.most = room;
                const double sag = SagOf(bead, chain);
                const double depth = sag > 1.0e-5 ? std::max(0.1 * bead.firstLeg, 2.0 * sag) : 0.0;
                const auto thickness = ThicknessAt(chain.seams.front(), first, second);
                for (const auto& piece : PiecesOf(chain, bead.spans, side == &corners.value.back)) {
                    bool isCut = false;
                    const auto solid = FilletPiece(piece, bead, depth, parts, ground, isCut);
                    if (!solid) {
                        return Out::Failure(solid.error);
                    }
                    if (out.length == 0.0) {
                        out.middle = MiddleOf(piece);
                    }
                    const auto sectionAt = [&](const Seam& seam, double parameter) { return FilletSection(bead, seam, parameter, thickness, isCut ? &ground : nullptr); };
                    Measure(piece, sectionAt, bead.firstLeg, out);
                    builder.Add(all, UnwrapShape(solid.value));
                }
            }
        }
        out.shape = WrapShape(all);
        return Out::Success(std::move(out));
    });
}

} // namespace spark3d::kernel
