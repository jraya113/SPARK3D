// Welds in grooves: V, bevel, U, J and square, with the cuts in the parts.
#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "weld_borders.hpp"
#include "weld_sweep.hpp"

#include <BRep_Builder.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS_Compound.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace spark3d::kernel {

namespace {

using namespace weld;

/// A point across the groove: from the edge of the first part towards the second one, and down into the plate.
struct Spot {
    double x = 0.0;
    double y = 0.0;
    bool isArc = false; // The middle of an arc
};
using Section = std::vector<Spot>;

/// What is the same all along a groove.
struct Groove {
    GrooveBead bead;
    bool isButt = true;      // Otherwise the first part stands on the second one
    bool isPrepared = false; // The parts have a groove already
    double thickness = 0.0;
    double gap = 0.0; // Between the parts now
    double leftRoot = 0.0;   // Where the groove starts and ends at the root
    double rightRoot = 0.0;
    double depth = 0.0; // Of the weld on this side
    double slope = 0.0; // The depth of the part that slopes

    [[nodiscard]] double Opening() const { return rightRoot - leftRoot; }
    [[nodiscard]] bool SlopesAtRight() const { return isButt && (bead.shape == GrooveShape::V || bead.shape == GrooveShape::U); }
};

constexpr double kOver = 0.5; // How far the tools reach out of the parts

/// One side of the groove, from the root up to `top`, for a root at x = 0 that opens towards larger x.
Section FlankOf(const Groove& groove, double top) {
    const auto& bead = groove.bead;
    const bool isWhole = bead.shape == GrooveShape::V || bead.shape == GrooveShape::U;
    const double angle = bead.angleDegrees * std::numbers::pi / 180.0 * (isWhole ? 0.5 : 1.0);
    if (bead.shape == GrooveShape::Square) {
        return {{0.0, top}};
    }
    if (bead.shape == GrooveShape::V || bead.shape == GrooveShape::Bevel) {
        return {{0.0, groove.slope}, {(groove.slope - top) * std::tan(angle), top}};
    }
    const double r = bead.rootRadius;
    const double middle = 0.5 * (0.5 * std::numbers::pi + angle);
    const Spot end{r * std::cos(angle), groove.slope - r + r * std::sin(angle)};
    return {{0.0, groove.slope}, {r * std::cos(middle), groove.slope - r + r * std::sin(middle), true}, end, {end.x + (end.y - top) * std::tan(angle), top}};
}

void Append(Section& section, const Spot& spot) {
    if (section.empty() || std::hypot(section.back().x - spot.x, section.back().y - spot.y) > 1.0e-6) {
        section.push_back(spot);
    }
}

/// The weld itself, from the root at the left around over its face.
Section BeadSection(const Groove& groove) {
    const auto& bead = groove.bead;
    Section out;
    double left = 0.0;
    double right = groove.gap;
    if (groove.isPrepared) {
        out = {{left, groove.depth}, {left, 0.0}};
    } else {
        const Section flank = FlankOf(groove, 0.0);
        const bool isOpen = groove.Opening() > 1.0e-6;
        const double bottom = isOpen ? groove.depth : groove.slope;
        Append(out, {groove.leftRoot, bottom});
        for (const auto& spot : flank) {
            Append(out, {groove.leftRoot - spot.x, spot.y, spot.isArc});
        }
        left = groove.leftRoot - flank.back().x;
        right = groove.rightRoot + (groove.SlopesAtRight() ? flank.back().x : 0.0);
    }
    if (std::abs(bead.bulge) > 1.0e-6) {
        out.push_back({0.5 * (left + right), -bead.bulge, true});
    }
    if (groove.isPrepared) {
        out.insert(out.end(), {{right, 0.0}, {right, groove.depth}});
        return out;
    }
    Section other = groove.SlopesAtRight() ? FlankOf(groove, 0.0) : Section{{0.0, 0.0}};
    std::reverse(other.begin(), other.end());
    for (const auto& spot : other) {
        Append(out, {groove.rightRoot + spot.x, spot.y, spot.isArc});
    }
    const double bottom = groove.Opening() > 1.0e-6 ? groove.depth : groove.slope;
    Append(out, {groove.rightRoot, bottom});
    if (std::hypot(out.front().x - out.back().x, out.front().y - out.back().y) < 1.0e-6) {
        out.pop_back();
    }
    return out;
}

/// What the groove takes away from one of the parts. Empty when that is nothing.
Section CutSection(const Groove& groove, bool isRight) {
    const auto& bead = groove.bead;
    const double root = isRight ? groove.rightRoot : groove.leftRoot;
    const double edge = isRight ? groove.gap : 0.0;
    const bool slopes = bead.shape != GrooveShape::Square && (!isRight || groove.SlopesAtRight());
    const double shorter = isRight ? root - edge : edge - root; // The root gap takes this off the end
    if (!slopes && shorter < 1.0e-6) {
        return {};
    }
    const double way = isRight ? 1.0 : -1.0;
    Section out;
    if (shorter > 1.0e-6) {
        out = {{edge - way * kOver, groove.thickness + kOver}, {root, groove.thickness + kOver}};
    } else {
        out = {{edge - way * kOver, groove.slope}};
    }
    if (slopes) {
        for (const auto& spot : FlankOf(groove, -kOver)) {
            Append(out, {root + way * spot.x, spot.y, spot.isArc});
        }
    } else {
        out.push_back({root, -kOver});
    }
    out.push_back({edge - way * kOver, -kOver});
    return out;
}

/// The directions across a groove.
struct Across {
    gp_Pnt edge;
    gp_Vec over; // To the second part
    gp_Vec down; // Into the plate
};

std::optional<Across> AcrossAt(const Seam& seam, double parameter, bool isButt) {
    if (!isButt) {
        const auto station = StationAt(seam, parameter);
        if (!station) {
            return std::nullopt;
        }
        const auto normal = NormalAt(seam.first, station->root);
        if (!normal) {
            return std::nullopt;
        }
        return Across{station->root.Translated(station->first * seam.gap), station->first.Reversed(), normal->Reversed()};
    }
    const gp_Pnt at = seam.curve->Value(parameter);
    const auto normal = NormalAt(seam.first, at);
    if (!normal) {
        return std::nullopt;
    }
    gp_Vec over = seam.WayAt(parameter).Crossed(*normal).Normalized();
    // Out of the face, which the middle of the seam shows best.
    const double middle = 0.5 * (seam.from + seam.to);
    const gp_Pnt there = seam.curve->Value(middle);
    const auto normalThere = NormalAt(seam.first, there);
    constexpr double kStep = 0.05;
    if (normalThere && DistanceTo(seam.first, there.Translated(seam.WayAt(middle).Crossed(*normalThere).Normalized() * kStep)) < 0.5 * kStep) {
        over.Reverse();
    }
    return Across{at, over, normal->Reversed()};
}

/// The throat is that of the weld on both sides together.
std::optional<WeldSection> GrooveSection(const Groove& groove, const Seam& seam, double parameter) {
    const auto across = AcrossAt(seam, parameter, groove.isButt);
    if (!across) {
        return std::nullopt;
    }
    WeldSection out;
    const int sides = groove.bead.bothSides ? 2 : 1;
    out.size = std::min(sides * groove.depth, groove.thickness);
    out.isWhole = out.size > groove.thickness - 1.0e-3;
    const double middle = 0.5 * (groove.isPrepared ? groove.gap : groove.leftRoot + groove.rightRoot);
    const gp_Vec up = across->down.Reversed();
    out.root = ToVec3(across->edge.Translated(across->over * middle + across->down * (sides == 2 ? groove.thickness : groove.depth)));
    out.throat = ToVec3(up);
    const double slope = groove.isPrepared ? 0.0 : FlankOf(groove, 0.0).back().x;
    const double left = groove.isPrepared ? 0.0 : groove.leftRoot - slope;
    const double right = groove.isPrepared ? groove.gap : groove.rightRoot + (groove.SlopesAtRight() ? slope : 0.0);
    const auto toe = [&](double x, const gp_Vec& away) {
        return WeldToe{ToVec3(across->edge.Translated(across->over * x)), ToVec3(away), ToVec3(up), groove.thickness};
    };
    out.toes = {toe(left, across->over.Reversed()), toe(right, across->over)};
    return out;
}

OutlineAt OutlinesOf(const Section& section, bool isButt, double fromBack) {
    return [=](const Seam& seam, double parameter) -> std::optional<Outline> {
        const auto across = AcrossAt(seam, parameter, isButt);
        if (!across) {
            return std::nullopt;
        }
        Outline out;
        for (const auto& spot : section) {
            const double down = fromBack > 0.0 ? fromBack - spot.y : spot.y;
            if (spot.isArc) {
                out.arcs.push_back(out.points.size());
            }
            out.points.push_back(across->edge.Translated(across->over * spot.x + across->down * down));
        }
        return out;
    };
}

/// Whether the edge of a part slopes already, so that there is material below when one looks down beside it.
bool IsPrepared(const Shape& body, const Seam& seam, bool isButt, double thickness) {
    const auto across = AcrossAt(seam, 0.5 * (seam.from + seam.to), isButt);
    if (!across) {
        return false;
    }
    IntCurvesFace_ShapeIntersector ray;
    ray.Load(UnwrapShape(body), 1.0e-6);
    const gp_Pnt beside = across->edge.Translated(across->over * 0.05);
    ray.PerformNearest(gp_Lin(beside, gp_Dir(across->down)), 0.0, thickness);
    return ray.IsDone() && ray.NbPnt() > 0;
}

const char* ProblemWith(const Groove& groove) {
    const auto& bead = groove.bead;
    if (bead.shape == GrooveShape::Square) {
        return groove.Opening() < 1.0e-6 && !groove.isPrepared ? "A square groove needs a root gap" : nullptr;
    }
    if (!groove.isButt && (bead.shape == GrooveShape::V || bead.shape == GrooveShape::U)) {
        return "Where one part stands on the other, choose a bevel or a J";
    }
    if (groove.slope < 0.01) {
        return "The root face leaves nothing for the slope";
    }
    const bool isRound = bead.shape == GrooveShape::U || bead.shape == GrooveShape::J;
    return isRound && (bead.rootRadius <= 0.0 || bead.rootRadius > groove.slope) ? "The radius at the root is larger than the groove is deep" : nullptr;
}

const char* ProblemOf(const GrooveBead& bead) {
    const bool isWhole = bead.shape == GrooveShape::V || bead.shape == GrooveShape::U;
    if (bead.shape != GrooveShape::Square && (bead.angleDegrees <= 0.0 || bead.angleDegrees > (isWhole ? 160.0 : 80.0))) {
        return isWhole ? "The angle must be between 0 and 160 degrees" : "The angle must be between 0 and 80 degrees";
    }
    if (bead.depth < 0.0 || bead.rootGap < 0.0 || bead.rootFace < 0.0 || bead.bulge < 0.0) {
        return "The sizes of the groove cannot be below 0";
    }
    return SpansProblem(bead.spans);
}

/// Fills in what follows from the parts, for the groove along a chain.
Groove GrooveFor(const GrooveBead& bead, const WeldFaces& first, const WeldFaces& second, const Chain& chain, bool isButt) {
    Groove out;
    out.bead = bead;
    out.isButt = isButt;
    const Seam& seam = chain.seams[chain.seams.size() / 2];
    const double one = ThicknessUnder(first.body, seam.first).value_or(0.0);
    const double two = isButt ? ThicknessUnder(second.body, seam.second).value_or(0.0) : one;
    out.thickness = one > 0.0 && two > 0.0 ? std::min(one, two) : std::max(one, two);
    out.gap = seam.gap;
    out.isPrepared = out.thickness > 0.0 && IsPrepared(first.body, seam, isButt, out.thickness);
    const double opening = std::max(out.gap, bead.rootGap);
    out.leftRoot = isButt ? 0.5 * (out.gap - opening) : out.gap - opening;
    out.rightRoot = isButt ? 0.5 * (out.gap + opening) : out.gap;
    const double whole = bead.bothSides ? 0.5 * out.thickness : out.thickness;
    out.depth = bead.depth > 0.0 ? std::min(bead.depth, whole) : whole;
    // A root face in the middle belongs to both sides.
    out.slope = out.depth - (bead.bothSides ? 0.5 * bead.rootFace : bead.rootFace);
    return out;
}

/// The seams of the groove, with the part that gets the slope first.
struct Found {
    std::vector<Chain> chains;
    bool isButt = true;
    bool isSwapped = false;
};

Result<Found> FindGroove(const WeldFaces& first, const WeldFaces& second, const GrooveBead& bead) {
    using Out = Result<Found>;
    // The faces beside a groove that is cut already are as far apart as it is wide.
    double thickest = 0.0;
    const ShapeMap faces = SubShapes(UnwrapShape(first.body), TopAbs_FACE);
    for (const int index : first.faces) {
        if (index >= 0 && index < faces.Extent()) {
            thickest = std::max(thickest, ThicknessUnder(first.body, TopoDS::Face(faces.FindKey(index + 1))).value_or(0.0));
        }
    }
    if (auto butts = FindButts(first, second, std::max(bead.mostGap, 2.5 * thickest), bead.allAround)) {
        return Out::Success({std::move(butts.value.chains), true, false});
    }
    FilletBead corner;
    corner.mostGap = bead.mostGap;
    corner.allAround = bead.allAround;
    // The wall is the part whose face ends at the seam.
    const auto standsThere = [](const std::vector<Chain>& chains) {
        const Seam& seam = chains.front().seams.front();
        const gp_Pnt at = seam.curve->Value(0.5 * (seam.from + seam.to));
        const ShapeMap edges = SubShapes(seam.first, TopAbs_EDGE);
        for (int i = 1; i <= edges.Extent(); ++i) {
            if (DistanceTo(edges.FindKey(i), at) < seam.gap + kTouch) {
                return true;
            }
        }
        return false;
    };
    auto wall = FindCorners(first, second, corner);
    if (wall && !wall.value.isSwapped && standsThere(wall.value.chains)) {
        return Out::Success({std::move(wall.value.chains), false, false});
    }
    auto other = FindCorners(second, first, corner);
    if (other && !other.value.isSwapped && standsThere(other.value.chains)) {
        return Out::Success({std::move(other.value.chains), false, true});
    }
    return Out::Failure("Select the two faces beside the groove: the tops of two plates that meet, or the side of a wall and the plate under it");
}

/// The part without the solids. Null when there are none.
Result<Shape> CutAway(const Shape& body, const std::vector<TopoDS_Shape>& tools, TopologyHistory& history) {
    if (tools.empty()) {
        return Result<Shape>::Success({});
    }
    const TopoDS_Shape tool = Joined(tools);
    return KernelAdapter::Boolean(body, WrapShape(tool), BooleanOp::Cut, &history);
}

struct Tools {
    std::vector<TopoDS_Shape> first;
    std::vector<TopoDS_Shape> second;
};

/// The cuts and the raw welds along one chain.
Result<bool> AddAlong(const Chain& chain, const Groove& groove, const Ground& ground, Tools& tools, std::vector<TopoDS_Shape>& beads, WeldBead& out) {
    using Out = Result<bool>;
    const int sides = groove.bead.bothSides ? 2 : 1;
    for (const auto& piece : PiecesOf(chain, groove.bead.spans, false)) {
        std::vector<TopoDS_Shape> own;
        for (int side = 0; side < sides; ++side) {
            const double fromBack = side == 0 ? 0.0 : groove.thickness;
            const auto along = [&](const Section& section) { return Sweep(piece, OutlinesOf(section, groove.isButt, fromBack), WeldCorner::Miter); };
            own.push_back(along(BeadSection(groove)));
            if (own.back().IsNull()) {
                return Out::Failure("The weld cannot follow this groove");
            }
            for (const bool isRight : {false, true}) {
                const Section section = groove.bead.cutsParts && !groove.isPrepared ? CutSection(groove, isRight) : Section();
                if (section.empty()) {
                    continue;
                }
                const TopoDS_Shape tool = along(section);
                if (tool.IsNull()) {
                    return Out::Failure("The groove cannot be cut into these parts");
                }
                (isRight ? tools.second : tools.first).push_back(tool);
            }
        }
        const bool isThrough = own.size() == 2 && (groove.Opening() > 1.0e-6 || groove.isPrepared) && groove.depth > 0.5 * groove.thickness - 1.0e-6;
        if (isThrough) {
            own = {Joined(own)};
        }
        const double size = 4.0 * groove.thickness + 2.0 * (groove.gap + groove.Opening() + groove.bead.bulge);
        for (const auto& solid : own) {
            beads.push_back(groove.isButt ? ground.TrimmedOverBoth(solid, size) : ground.Trimmed(solid, size));
        }
        if (out.length == 0.0) {
            out.middle = MiddleOf(piece);
        }
        Measure(piece, [&](const Seam& seam, double parameter) { return GrooveSection(groove, seam, parameter); }, groove.thickness, out);
    }
    return Out::Success(true);
}

Result<GrooveWeld> Make(const WeldFaces& first, const WeldFaces& second, const GrooveBead& bead, const Found& found) {
    using Out = Result<GrooveWeld>;
    GrooveWeld out;
    Tools tools;
    std::vector<TopoDS_Shape> beads;
    const std::vector<TopoDS_Shape> before{UnwrapShape(first.body), UnwrapShape(second.body)};
    out.bead.isClosed = std::all_of(found.chains.begin(), found.chains.end(), [](const Chain& chain) { return chain.isClosed; });
    for (const auto& chain : found.chains) {
        const Groove groove = GrooveFor(bead, first, second, chain, found.isButt);
        if (groove.thickness <= 0.0) {
            return Out::Failure("The part has no face at the back that says how thick it is");
        }
        if (!groove.isPrepared && groove.gap > bead.mostGap + kTouch) {
            return Out::Failure("The parts are too far apart");
        }
        if (const char* problem = groove.isPrepared ? nullptr : ProblemWith(groove)) {
            return Out::Failure(problem);
        }
        out.wasPrepared = out.wasPrepared || groove.isPrepared;
        out.thickness = groove.thickness;
        if (const auto added = AddAlong(chain, groove, Ground(chain, before), tools, beads, out.bead); !added) {
            return Out::Failure(added.error);
        }
    }
    const auto one = CutAway(first.body, tools.first, out.firstHistory);
    const auto two = CutAway(second.body, tools.second, out.secondHistory);
    if (!one || !two) {
        return Out::Failure(one ? two.error : one.error);
    }
    out.first = one.value;
    out.second = two.value;
    const std::vector<TopoDS_Shape> parts{UnwrapShape(out.first.IsNull() ? first.body : out.first), UnwrapShape(out.second.IsNull() ? second.body : out.second)};
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    for (const auto& raw : beads) {
        const auto solid = Checked(OutsideOf(raw, parts, out.wasPrepared || !bead.cutsParts), "The weld does not fit into this groove");
        if (!solid) {
            return Out::Failure(solid.error);
        }
        builder.Add(all, UnwrapShape(solid.value));
    }
    out.bead.shape = WrapShape(all);
    return Out::Success(std::move(out));
}

} // namespace

Result<GrooveWeld> MakeGrooveBead(const WeldFaces& first, const WeldFaces& second, const GrooveBead& bead) {
    using Out = Result<GrooveWeld>;
    if (const char* problem = ProblemOf(bead)) {
        return Out::Failure(problem);
    }
    if (first.body.IsNull() || second.body.IsNull() || first.faces.empty() || second.faces.empty()) {
        return Out::Failure("Select a face of each part");
    }
    if (UnwrapShape(first.body).IsSame(UnwrapShape(second.body))) {
        return Out::Failure("A groove weld joins two parts. These faces belong to one");
    }
    return Guarded("The groove could not be made", [&]() -> Out {
        const auto found = FindGroove(first, second, bead);
        if (!found) {
            return Out::Failure(found.error);
        }
        if (!found.value.isSwapped) {
            return Make(first, second, bead, found.value);
        }
        auto made = Make(second, first, bead, found.value);
        std::swap(made.value.first, made.value.second);
        std::swap(made.value.firstHistory, made.value.secondHistory);
        return made;
    });
}

} // namespace spark3d::kernel
