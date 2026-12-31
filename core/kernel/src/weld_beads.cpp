#include "spark3d/kernel/weld_beads.hpp"

#include "solid_helpers.hpp"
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

Legs LegsAt(const FilletBead& bead, const Station& station) {
    if (bead.isThroat) {
        const double leg = bead.firstLeg / std::cos(0.5 * station.Angle());
        return {leg, leg};
    }
    return {bead.firstLeg, bead.secondLeg > 0.0 ? bead.secondLeg : bead.firstLeg};
}

/// The section of a fillet: from the root along both faces, and straight or round in between. `depth` moves the
/// root into the parts, for faces that are curved across the weld.
std::optional<Outline> FilletOutline(const FilletBead& bead, const Seam& seam, double parameter, double depth) {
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
double SagOf(const FilletBead& bead, const Chain& chain) {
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

std::optional<WeldSection> FilletSection(const FilletBead& bead, const Seam& seam, double parameter, const std::array<double, 2>& thickness) {
    const auto station = StationAt(seam, parameter);
    if (!station) {
        return std::nullopt;
    }
    const Legs legs = LegsAt(bead, *station);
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

bool StandsOver(const FilletBead& bead, const Chain& chain) {
    return std::any_of(chain.seams.begin(), chain.seams.end(), [&](const Seam& seam) {
        const auto station = StationAt(seam, 0.5 * (seam.from + seam.to));
        if (!station) {
            return false;
        }
        const Legs legs = LegsAt(bead, *station);
        const gp_Pnt one = OnSurface(seam.first, station->root.Translated(station->first * (legs.first + seam.gap)));
        const gp_Pnt two = OnSurface(seam.second, station->root.Translated(station->second * legs.second));
        return DistanceTo(seam.first, one) > 0.01 || DistanceTo(seam.second, two) > 0.01;
    });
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

Result<Shape> FilletPiece(const Chain& piece, const FilletBead& bead, double depth, const std::vector<TopoDS_Shape>& parts) {
    const auto outlineAt = [&](const Seam& seam, double parameter) { return FilletOutline(bead, seam, parameter, depth); };
    TopoDS_Shape solid = Sweep(piece, outlineAt, bead.corner);
    if (!solid.IsNull()) {
        solid = OutsideOf(solid, parts, depth > 0.0);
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
        FilletBead bead = wanted;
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
                const double sag = SagOf(bead, chain);
                const double depth = sag > 1.0e-5 ? std::max(0.1 * bead.firstLeg, 2.0 * sag) : 0.0;
                out.standsOver = out.standsOver || StandsOver(bead, chain);
                const auto thickness = ThicknessAt(chain.seams.front(), first, second);
                const auto sectionAt = [&](const Seam& seam, double parameter) { return FilletSection(bead, seam, parameter, thickness); };
                for (const auto& piece : PiecesOf(chain, bead.spans, side == &corners.value.back)) {
                    const auto solid = FilletPiece(piece, bead, depth, parts);
                    if (!solid) {
                        return Out::Failure(solid.error);
                    }
                    if (out.length == 0.0) {
                        out.middle = MiddleOf(piece);
                    }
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
