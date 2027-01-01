#include "bend_roll.hpp"
#include "sheet_development.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

TopoDS_Shape Moved(const TopoDS_Shape& shape, const gp_Trsf& move) {
    return BRepBuilderAPI_Transform(shape, move, true).Shape();
}

bool IsOn(const TopoDS_Shape& shape, const gp_Pnt& point) {
    const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(point).Vertex(), shape);
    return distance.IsDone() && distance.Value() < kLengthTolerance;
}

/// Whether a piece of the flat sheet touches the line where the bend begins, and the one where it ends.
std::pair<bool, bool> Touches(const TopoDS_Shape& piece, const OpenBend& bend) {
    const gp_Vec x(bend.roll.frame.XDirection());
    const gp_Vec y(bend.roll.frame.YDirection());
    const gp_Vec z(bend.roll.frame.Direction());
    const double width = bend.roll.angle * bend.roll.neutralRadius;
    std::pair<bool, bool> touches{false, false};
    const ShapeMap sides = SubShapes(piece, TopAbs_FACE);
    for (int i = 1; i <= sides.Extent(); ++i) {
        const auto at = PointInside(TopoDS::Face(sides(i)));
        if (!at || !at->normal.IsParallel(gp_Dir(x), kAngleTolerance)) {
            continue;
        }
        const gp_Vec offset(bend.roll.frame.Location(), at->point);
        const double height = offset.Dot(z);
        const double along = offset.Dot(y);
        if (height > 0.0 || height < -bend.roll.thickness || along < bend.low || along > bend.high) {
            continue;
        }
        const bool forward = gp_Vec(at->normal).Dot(x) > 0.0;
        touches.first = touches.first || (forward && std::abs(offset.Dot(x)) < kLengthTolerance);
        touches.second = touches.second || (!forward && std::abs(offset.Dot(x) - width) < kLengthTolerance);
    }
    return touches;
}

/// Checks the joined pieces and describes where the faces went.
kernel::Result<SheetEdit> Assemble(const TopoDS_Shape& before, const std::vector<TopoDS_Shape>& parts,
                                   const std::vector<gp_Trsf>& moves, const std::vector<FaceTrace>& traces) {
    using Out = kernel::Result<SheetEdit>;
    double expected = 0.0;
    for (const auto& part : parts) {
        expected += VolumeOf(part);
    }
    const TopoDS_Shape joined = JoinAll(parts);
    kernel::Shape made = joined.IsNull() ? kernel::Shape() : kernel::FromOcctShape(joined);
    if (joined.IsNull() || !kernel::KernelAdapter::Validate(made).isValid || OnlySolid(joined).IsNull()) {
        return Out::Failure("The pieces of the sheet could not be joined");
    }
    if (VolumeOf(joined) < expected * (1.0 - 1.0e-6) - 1.0e-6) {
        return Out::Failure("The moved part would run into the rest of the sheet");
    }
    auto history = TraceMoved(before, joined, moves);
    AddTraces(history, joined, traces);
    return Out::Success({made, std::move(history)});
}

} // namespace

namespace {

/// Folds bends of a flat sheet
class BendFolding {
public:
    BendFolding(const TopoDS_Solid& sheet, const std::vector<OpenBend>& bends, const std::optional<gp_Pnt>& anchor)
        : sheet_(sheet), bends_(bends), anchor_(anchor) {}

    kernel::Result<SheetEdit> Run();

private:
    using Out = kernel::Result<SheetEdit>;

    struct Strip {
        std::vector<TopoDS_Shape> parts;
        std::vector<FaceTrace> traces;
    };

    std::string CutStrips();
    std::string PlaceParts();
    kernel::Result<SheetEdit> JoinParts();

    const TopoDS_Solid& sheet_;
    const std::vector<OpenBend>& bends_;
    const std::optional<gp_Pnt>& anchor_;
    TopoDS_Shape solid_;
    ShapeMap before_;
    std::vector<Strip> strips_;
    TopoDS_Shape rest_;
    ShapeMap pieces_;
    std::size_t count_ = 0;
    std::vector<std::vector<std::pair<bool, bool>>> touches_;
    std::vector<std::optional<gp_Trsf>> places_;
    std::vector<std::optional<gp_Trsf>> bendPlaces_;
};

kernel::Result<SheetEdit> BendFolding::Run() {
    solid_ = BRepBuilderAPI_Copy(sheet_).Shape();
    before_ = SubShapes(sheet_, TopAbs_FACE);

    rest_ = solid_;
    if (const std::string problem = CutStrips(); !problem.empty()) {
        return Out::Failure(problem);
    }

    // From the piece that stays, every bend leads on to the next pieces.
    pieces_ = SubShapes(rest_, TopAbs_SOLID);
    count_ = static_cast<std::size_t>(pieces_.Extent());
    touches_ = std::vector<std::vector<std::pair<bool, bool>>>(bends_.size());
    if (const std::string problem = PlaceParts(); !problem.empty()) {
        return Out::Failure(problem);
    }

    return JoinParts();
}

std::string BendFolding::CutStrips() {
    for (const auto& bend : bends_) {
        const RollSpec& roll = bend.roll;
        const gp_Dir up = roll.frame.Direction();
        const gp_Trsf unplace = [&] {
            gp_Trsf t;
            t.SetTransformation(roll.frame);
            return t;
        }();
        const TopoDS_Shape material = Overlap(solid_, bend.zone);
        rest_ = CutAway(rest_, bend.zone);
        if (material.IsNull() || rest_.IsNull()) {
            return "The sheet could not be divided at the bend";
        }
        Strip strip;
        double area = 0.0;
        const ShapeMap faces = SubShapes(material, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face& face = TopoDS::Face(faces(i));
            const auto at = PointInside(face);
            if (!at || !at->normal.IsEqual(up, kAngleTolerance) ||
                std::abs(at->point.Transformed(unplace).Z()) > kLengthTolerance) {
                continue;
            }
            area += AreaOf(face);
            strip.parts.push_back(RollFace(face, roll));
            if (strip.parts.back().IsNull()) {
                return "The bend could not be made";
            }
            for (int f = 1; f <= before_.Extent(); ++f) {
                const auto normal = NormalAt(TopoDS::Face(before_(f)), at->point);
                if (!normal || !normal->IsEqual(up, kAngleTolerance) || !IsOn(before_(f), at->point)) {
                    continue;
                }
                const double turn = at->point.Transformed(unplace).X() / roll.neutralRadius;
                const gp_Vec back = gp_Vec(roll.frame.XDirection()) * (-turn * roll.neutralRadius);
                strip.traces.push_back({f - 1, {at->point.Translated(back).Rotated(AxisOf(roll), turn),
                                                up.Rotated(AxisOf(roll), turn)}});
                break;
            }
        }
        if (strip.parts.empty()) {
            return "The fold line does not cross the sheet";
        }
        if (std::abs(VolumeOf(material) - area * roll.thickness) > 1.0e-3 * area * roll.thickness) {
            return "There is more than a plain sheet at the fold line, such as another flange or a "
                   "countersink";
        }
        strips_.push_back(std::move(strip));
    }
    return {};
}

std::string BendFolding::PlaceParts() {
    for (std::size_t b = 0; b < bends_.size(); ++b) {
        for (std::size_t p = 0; p < count_; ++p) {
            touches_[b].push_back(Touches(pieces_(static_cast<int>(p) + 1), bends_[b]));
            if (touches_[b][p].first && touches_[b][p].second) {
                return "The fold line must divide the sheet into two parts. Cut a rip or a relief first";
            }
        }
        const auto any = [&](bool atEnd) {
            return std::any_of(touches_[b].begin(), touches_[b].end(),
                               [&](const auto& t) { return atEnd ? t.second : t.first; });
        };
        if (!any(false) || !any(true)) {
            return "The fold line must cross the sheet, with room for the bend on both sides";
        }
    }
    places_ = std::vector<std::optional<gp_Trsf>>(count_);
    bendPlaces_ = std::vector<std::optional<gp_Trsf>>(bends_.size());
    std::deque<std::size_t> open;
    const auto put = [&](std::size_t piece, const gp_Trsf& place) {
        if (!places_[piece]) {
            places_[piece] = place;
            open.push_back(piece);
        }
    };
    for (std::size_t p = 0; p < count_; ++p) {
        if (anchor_ ? IsOn(pieces_(static_cast<int>(p) + 1), *anchor_) : touches_[0][p].first) {
            put(p, gp_Trsf());
            break;
        }
    }
    if (open.empty() && anchor_) {
        return "The face that stays in place is gone";
    }
    while (!open.empty()) {
        const std::size_t piece = open.front();
        open.pop_front();
        for (std::size_t b = 0; b < bends_.size(); ++b) {
            const auto [atStart, atEnd] = touches_[b][piece];
            if (bendPlaces_[b] || (!atStart && !atEnd)) {
                continue;
            }
            const gp_Trsf behind = MoveBehind(bends_[b].roll);
            bendPlaces_[b] = atStart ? *places_[piece] : *places_[piece] * behind.Inverted();
            for (std::size_t p = 0; p < count_; ++p) {
                if (touches_[b][p].first) {
                    put(p, *bendPlaces_[b]);
                } else if (touches_[b][p].second) {
                    put(p, *bendPlaces_[b] * behind);
                }
            }
        }
    }
    return {};
}

kernel::Result<SheetEdit> BendFolding::JoinParts() {
    std::vector<TopoDS_Shape> parts;
    std::vector<gp_Trsf> moves;
    std::vector<FaceTrace> traces;
    for (std::size_t p = 0; p < count_; ++p) {
        if (!places_[p]) {
            if (!anchor_) { // A part beside the line of a single fold stays where it is.
                places_[p] = gp_Trsf();
            } else {
                return Out::Failure("A part of the sheet is not joined to the rest by a bend");
            }
        }
        parts.push_back(Moved(pieces_(static_cast<int>(p) + 1), *places_[p]));
        moves.push_back(*places_[p]);
    }
    for (std::size_t b = 0; b < bends_.size(); ++b) {
        for (const auto& part : strips_[b].parts) {
            parts.push_back(Moved(part, *bendPlaces_[b]));
        }
        for (FaceTrace trace : strips_[b].traces) {
            trace.after = {trace.after.point.Transformed(*bendPlaces_[b]), trace.after.normal.Transformed(*bendPlaces_[b])};
            traces.push_back(trace);
        }
    }
    return Assemble(sheet_, parts, moves, anchor_ ? traces : std::vector<FaceTrace>{}); // A fold makes a new face
}

} // namespace

kernel::Result<SheetEdit> FoldBends(
    const TopoDS_Solid& sheet, const std::vector<OpenBend>& bends, const std::optional<gp_Pnt>& anchor) {
    return BendFolding(sheet, bends, anchor).Run();
}

namespace {

/// Unfolds bends of a sheet
class SheetUnfolding {
public:
    SheetUnfolding(const kernel::Shape& sheet, const UnfoldOptions& options, const std::vector<int>& bendFaces,
                   const OpenBendsPtr& open)
        : sheet_(sheet), options_(options), bendFaces_(bendFaces), open_(open) {}

    kernel::Result<UnfoldEdit> Run();

private:
    using Out = kernel::Result<UnfoldEdit>;

    std::string ChooseBends();
    std::string DivideSheet();
    std::string JoinPieces();

    const kernel::Shape& sheet_;
    const UnfoldOptions& options_;
    const std::vector<int>& bendFaces_;
    const OpenBendsPtr& open_;
    const SheetDevelopment* flat_ = nullptr;
    const std::vector<SheetRegion>* regions_ = nullptr;
    double t_ = 0.0;
    std::vector<bool> chosen_;
    std::shared_ptr<OpenBends> pending_;
    std::vector<gp_Trsf> places_;
    std::vector<TopoDS_Shape> parts_;
    std::vector<FaceTrace> traces_;
    TopoDS_Shape solid_;
    TopoDS_Shape rest_;
    std::vector<gp_Trsf> moves_;
};

kernel::Result<UnfoldEdit> SheetUnfolding::Run() {
    const auto developed = SheetMetalEngine::Develop(sheet_, options_);
    if (!developed) {
        return Out::Failure(developed.error);
    }
    flat_ = &*developed.value;
    if (flat_->regions.front().isBend) {
        return Out::Failure("Select a flat face that stays in place. This sheet has none, but its flat pattern works");
    }
    {
        if (const std::string problem = ChooseBends(); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (std::none_of(chosen_.begin(), chosen_.end(), [](bool c) { return c; })) {
            return Out::Failure("The sheet has no bends to unfold");
        }

        pending_ = std::make_shared<OpenBends>();
        places_ = std::vector<gp_Trsf>(regions_->size());
        solid_ = BRepBuilderAPI_Copy(flat_->solid).Shape();
        rest_ = solid_;
        if (const std::string problem = DivideSheet(); !problem.empty()) {
            return Out::Failure(problem);
        }

        if (const std::string problem = JoinPieces(); !problem.empty()) {
            return Out::Failure(problem);
        }
        auto sheetNow = Assemble(flat_->solid, parts_, moves_, traces_);
        return sheetNow ? Out::Success({std::move(sheetNow.value), pending_}) : Out::Failure(sheetNow.error);
    }
}

std::string SheetUnfolding::ChooseBends() {
    regions_ = &flat_->regions;
    t_ = flat_->thickness;
    const ShapeMap faces = SubShapes(flat_->solid, TopAbs_FACE);
    chosen_ = std::vector<bool>(regions_->size(), false);
    for (std::size_t i = 0; i < regions_->size(); ++i) {
        chosen_[i] = (*regions_)[i].isBend && bendFaces_.empty();
    }
    for (const int index : bendFaces_) {
        bool found = false;
        const BRepAdaptor_Surface surface(
            TopoDS::Face(faces(std::clamp(index + 1, 1, faces.Extent()))), false);
        const auto inside = PointInside(surface.Face());
        for (std::size_t i = 0; i < regions_->size() && inside && surface.GetType() == GeomAbs_Cylinder; ++i) {
            const auto& bend = (*regions_)[i];
            const double radius = surface.Cylinder().Radius();
            if (bend.isBend &&
                (surface.Cylinder().Axis().IsCoaxial(bend.axis, kAngleTolerance, 0.01) ||
                 surface.Cylinder().Axis().Reversed().IsCoaxial(bend.axis, kAngleTolerance, 0.01)) &&
                std::min(std::abs(radius - bend.innerRadius), std::abs(radius - bend.innerRadius - t_)) < 0.02 * t_ &&
                bend.TurnOf(inside->point) < bend.angle + kAngleTolerance) {
                chosen_[i] = true;
                found = true;
            }
        }
        if (!found) {
            return "Select round faces of bends";
        }
    }
    return {};
}

std::string SheetUnfolding::DivideSheet() {
    for (std::size_t i = 0; i < regions_->size(); ++i) {
        const SheetRegion& region = (*regions_)[i];
        const auto roll = [&](const SheetRegion& bend) {
            RollSpec spec;
            const gp_Trsf back = bend.toFlat.Inverted();
            spec.frame = gp_Ax3(bend.start, gp_Dir(0.0, 0.0, 1.0).Transformed(back),
                                gp_Dir(bend.out.X(), bend.out.Y(), 0.0).Transformed(back));
            spec.angle = bend.angle;
            spec.innerRadius = bend.innerRadius;
            spec.neutralRadius = bend.neutralRadius;
            spec.thickness = t_;
            spec.up = bend.up;
            return spec;
        };
        if (region.parent >= 0) {
            const auto from = static_cast<std::size_t>(region.parent);
            places_[i] = chosen_[from] ? places_[from] * MoveBehind(roll((*regions_)[from])).Inverted() : places_[from];
        }
        if (!chosen_[i]) {
            continue;
        }
        OpenBend bend;
        bend.roll = roll(region);
        const gp_Trsf back = region.toFlat.Inverted();
        kernel::Plane3 plane;
        const gp_Pnt o = gp_Pnt(0.0, 0.0, 0.0).Transformed(back);
        const gp_Dir n = gp_Dir(0.0, 0.0, 1.0).Transformed(back);
        const gp_Dir x = gp_Dir(1.0, 0.0, 0.0).Transformed(back);
        plane = {{o.X(), o.Y(), o.Z()}, {n.X(), n.Y(), n.Z()}, {x.X(), x.Y(), x.Z()}};
        const auto flatten = [&](bool withHoles) {
            std::vector<kernel::ProfileCurve> curves;
            const TopoDS_Shape border = withHoles ? TopoDS_Shape(region.face) : BRepTools::OuterWire(region.face);
            for (TopExp_Explorer edges(border, TopAbs_EDGE); edges.More(); edges.Next()) {
                if (auto curve = FlattenEdge(region, TopoDS::Edge(edges.Current()))) {
                    curves.push_back(std::move(*curve));
                }
            }
            return kernel::MakeProfileFaces(curves, plane);
        };
        const auto whole = flatten(false);
        const auto pierced = flatten(true);
        if (!whole || !pierced) {
            return "A bend could not be unfolded: " + (whole ? pierced.error : whole.error);
        }
        const ShapeMap wholeFaces = SubShapes(kernel::OcctShape(whole.value), TopAbs_FACE);
        if (wholeFaces.Extent() != 1) {
            return "A bend could not be unfolded, because its outline is damaged";
        }
        const gp_Vec down = gp_Vec(n) * -t_;
        const auto oriented = [&](const TopoDS_Shape& face) {
            const auto at = PointInside(TopoDS::Face(face));
            return TopoDS::Face(at && at->normal.Dot(n) < 0.0 ? face.Reversed() : face);
        };
        const TopoDS_Shape bent = RollFace(oriented(wholeFaces(1)), bend.roll);
        rest_ = bent.IsNull() ? TopoDS_Shape() : CutAway(rest_, bent);
        if (rest_.IsNull()) {
            return "A bend could not be cut out of the sheet";
        }
        const ShapeMap openFaces = SubShapes(kernel::OcctShape(pierced.value), TopAbs_FACE);
        for (int f = 1; f <= openFaces.Extent(); ++f) {
            parts_.push_back(Moved(BRepPrimAPI_MakePrism(oriented(openFaces(f)), down).Shape(), places_[i]));
        }
        if (const auto at = PointInside(TopoDS::Face(openFaces(1)))) {
            traces_.push_back({region.faceIndex, {at->point.Transformed(places_[i]), n.Transformed(places_[i])}});
        }

        bend.zone = Moved(BRepPrimAPI_MakePrism(oriented(wholeFaces(1)), down).Shape(), places_[i]);
        bend.roll.frame.Transform(places_[i]);
        const gp_Vec along(bend.roll.frame.YDirection());
        bend.low = ReachOf(solid_);
        bend.high = -bend.low;
        const ShapeMap corners = SubShapes(bend.zone, TopAbs_VERTEX);
        for (int c = 1; c <= corners.Extent(); ++c) {
            const double at = gp_Vec(bend.roll.frame.Location(), BRep_Tool::Pnt(TopoDS::Vertex(corners(c)))).Dot(along);
            bend.low = std::min(bend.low, at);
            bend.high = std::max(bend.high, at);
        }
        pending_->bends.push_back(std::move(bend));
    }
    return {};
}

std::string SheetUnfolding::JoinPieces() {
    const auto placeOf = [&](const TopoDS_Shape& piece) -> std::optional<gp_Trsf> {
        for (std::size_t i = 0; i < regions_->size(); ++i) {
            const auto inside = chosen_[i] ? std::nullopt : PointInside((*regions_)[i].face);
            if (inside && IsOn(piece, inside->point)) {
                return places_[i];
            }
        }
        return std::nullopt;
    };
    const ShapeMap pieces = SubShapes(rest_, TopAbs_SOLID);
    for (int i = 1; i <= pieces.Extent(); ++i) {
        const auto place = placeOf(pieces(i));
        if (place) {
            parts_.push_back(Moved(pieces(i), *place));
            moves_.push_back(*place);
        } else if (VolumeOf(pieces(i)) > t_ * t_ * t_) {
            return "A part of the sheet hangs on a bend only, so it cannot be unfolded";
        } // Else a sliver, from a hole that is not at a right angle to the bend
    }
    const auto anchor = PointInside(regions_->front().face);
    pending_->anchor = anchor->point;
    if (open_) {
        for (OpenBend bend : open_->bends) {
            // The bend moves with the piece it lies in.
            const auto inside = [&]() -> std::optional<gp_Trsf> {
                for (int i = 1; i <= pieces.Extent(); ++i) {
                    if (VolumeOf(Overlap(pieces(i), bend.zone)) > 0.5 * VolumeOf(bend.zone)) {
                        return placeOf(pieces(i));
                    }
                }
                return std::nullopt;
            }();
            if (!inside) {
                return "Fold the bends again that lie flat already, before you unfold others";
            }
            bend.zone = Moved(bend.zone, *inside);
            bend.roll.frame.Transform(*inside);
            pending_->bends.push_back(std::move(bend));
        }
    }
    return {};
}

} // namespace

kernel::Result<UnfoldEdit> SheetMetalEngine::Unfold(const kernel::Shape& sheet, const UnfoldOptions& options,
                                                    const std::vector<int>& bendFaces, const OpenBendsPtr& open) {
    return Guarded("The sheet could not be unfolded", [&]() { return SheetUnfolding(sheet, options, bendFaces, open).Run(); });
}

kernel::Result<SheetEdit> SheetMetalEngine::Refold(const kernel::Shape& sheet, const OpenBendsPtr& bends) {
    using Out = kernel::Result<SheetEdit>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    if (!bends || bends->bends.empty()) {
        return Out::Failure("No bend of this sheet lies flat. Unfold it first");
    }
    if (solid.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can be folded");
    }
    return Guarded("The sheet could not be folded again",
                   [&] { return FoldBends(solid, bends->bends, bends->anchor); });
}

} // namespace spark3d::sheetmetal
