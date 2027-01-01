#include "view_compute.hpp"

#include "bent_section.hpp"
#include "cut_views.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"
#include "view_parts.hpp"
#include "view_print.hpp"

#include <BRepBndLib.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

namespace {

/// Makes the lines of one view
class ViewMaking {
public:
    ViewMaking(const std::vector<Body>& bodies, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts,
               std::vector<ShadedShape>& faces)
        : bodies_(bodies), trails_(trails), frame_(frame), cuts_(cuts), faces_(faces) {}

    ViewGeometry Run();

private:
    bool StaysWhole(const Body& body);
    static bool IsAnyLeft(const TopoDS_Shape& shape);
    void CutBodies(bool unfolds, std::vector<TopoDS_Shape>& left, const std::vector<FlatStretch>& flat, std::vector<Body>& turned,
                   std::map<std::string, const FlatStretch*>& homes, std::vector<Seam>& seams, StretchOutlines& stretches);
    void DrawBodies(std::vector<TopoDS_Shape>& left, std::vector<std::optional<double>>& levels, const BRep_Builder& builder,
                    const TopoDS_Compound& all, bool unfolds, std::vector<Body>& turned, std::vector<TopoDS_Shape>& shown,
                    std::vector<const Body*>& owners);
    void AddDetails(bool unfolds, std::map<std::string, const FlatStretch*>& homes, const DrawnLines& drawn,
                    const std::vector<FlatStretch>& flat, const std::vector<TopoDS_Shape>& shown,
                    const std::vector<const Body*>& owners, double slack, const std::vector<Seam>& seams,
                    const StretchOutlines& stretches, std::vector<std::optional<double>>& levels, const TopoDS_Compound& all);

    const std::vector<Body>& bodies_;
    const std::vector<Trail>& trails_;
    const Frame& frame_;
    const Cuts& cuts_;
    std::vector<ShadedShape>& faces_;
    ViewGeometry out_;
    const Cut* cut_ = nullptr;
};

ViewGeometry ViewMaking::Run() {
    cut_ = cuts_.half ? &*cuts_.half : nullptr;
    try {
        if (!cuts_.slices.empty()) {
            ComputeSlices(bodies_, frame_, cuts_.slices, out_, faces_);
            return out_;
        }
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        std::vector<TopoDS_Shape> left;
        StretchOutlines stretches;
        const bool unfolds = cut_ && cut_->bent && cut_->bent->unfolds;
        const auto flat = unfolds ? FlatStretches(*cut_->bent) : std::vector<FlatStretch>{};
        std::vector<Seam> seams(flat.empty() ? 0 : flat.size() - 1);
        for (std::size_t i = 0; i < seams.size(); ++i) {
            seams[i].at = flat[i].to;
            seams[i].isOpen = flat[i].isWhole != flat[i + 1].isWhole;
        }
        std::vector<Body> turned; // Threads turn together with what they are on.
        std::map<std::string, const FlatStretch*> homes; // Where a section that is turned flat shows a whole body
        CutBodies(unfolds, left, flat, turned, homes, seams, stretches);
        std::vector<std::optional<double>> levels;
        std::vector<TopoDS_Shape> shown;
        std::vector<const Body*> owners;
        DrawBodies(left, levels, builder, all, unfolds, turned, shown, owners);
        if (shown.empty()) {
            out_.error = cut_ ? "The cutting line does not leave anything to see" : "There is no body to see";
            return out_;
        }
        const double slack = AddLines(all, frame_, out_);
        FindBounds(out_);

        const DrawnLines drawn(out_.curves, slack);
        AddDetails(unfolds, homes, drawn, flat, shown, owners, slack, seams, stretches, levels, all);
    } catch (const Standard_Failure& failure) {
        out_ = {};
        out_.error = std::string("This view could not be drawn: ") + failure.what();
    }
    return out_;
}

bool ViewMaking::StaysWhole(const Body& body) {
    return cuts_.whole.contains(body.id);
}

bool ViewMaking::IsAnyLeft(const TopoDS_Shape& shape) {
    return !shape.IsNull() && TopExp_Explorer(shape, TopAbs_FACE).More();
}

void ViewMaking::CutBodies(bool unfolds, std::vector<TopoDS_Shape>& left, const std::vector<FlatStretch>& flat,
                           std::vector<Body>& turned, std::map<std::string, const FlatStretch*>& homes, std::vector<Seam>& seams,
                           StretchOutlines& stretches) {
    for (const auto& body : bodies_) {
        // A whole body is there when the section would show any of it.
        if (cut_ && StaysWhole(body) && !unfolds) {
            left.push_back(IsAnyLeft(cut_->bent ? CutAlong(body.shape, *cut_->bent).shape : Halved(body.shape, *cut_, frame_))
                               ? body.shape
                               : TopoDS_Shape());
            continue;
        }
        if (cut_ && StaysWhole(body)) {
            Bnd_Box bounds;
            BRepBndLib::Add(body.shape, bounds);
            const gp_Pnt middle = bounds.IsVoid() ? gp_Pnt() : gp_Pnt(0.5 * (bounds.CornerMin().XYZ() + bounds.CornerMax().XYZ()));
            const FlatStretch* home = nullptr;
            for (const auto& stretch : flat) {
                const double along = AlongFlat(*cut_->bent, From(middle.Transformed(stretch.motion)));
                const bool holdsMiddle = along >= stretch.from - kSame && along <= stretch.to + kSame;
                if ((!home || holdsMiddle) && IsAnyLeft(PieceOf(body.shape, *cut_->bent, stretch))) {
                    home = &stretch;
                }
            }
            left.push_back(home ? body.shape.Moved(TopLoc_Location(home->motion)) : TopoDS_Shape());
            turned.push_back({body.id, {}, {}, body.color, {}});
            if (home) {
                homes[body.id] = home;
                turned.back().threads = body.threads;
                for (auto& thread : turned.back().threads) {
                    thread.Move(home->motion);
                }
            }
            continue;
        }
        if (unfolds) {
            left.push_back(TurnedFlat(body, *cut_, flat, frame_, static_cast<int>(left.size()), seams, out_.cuts));
            turned.push_back({body.id, {}, {}, body.color, {}});
            for (const auto& thread : body.threads) {
                for (const auto& stretch : flat) {
                    auto moved = thread;
                    moved.Move(stretch.motion);
                    if (Shows(*cut_->bent, {{}, {}, stretch.from, stretch.to, stretch.openStart, stretch.openEnd, true, {}}, moved.Middle())) {
                        turned.back().threads.push_back(std::move(moved));
                        break;
                    }
                }
            }
            continue;
        }
        if (cut_ && cut_->bent) {
            auto result = CutAlong(body.shape, *cut_->bent);
            left.push_back(std::move(result.shape));
            stretches.resize(result.faces.size());
            for (std::size_t i = 0; i < result.faces.size(); ++i) {
                for (const auto& face : result.faces[i]) {
                    auto outlined = Outlined(face, frame_, static_cast<int>(left.size()) - 1);
                    stretches[i].insert(stretches[i].end(), outlined.outline.begin(), outlined.outline.end());
                    if (IsFacing(face, frame_)) {
                        out_.cuts.push_back(std::move(outlined));
                    }
                }
            }
            continue;
        }
        left.push_back(cut_ ? Halved(body.shape, *cut_, frame_) : body.shape);
    }
}

void ViewMaking::DrawBodies(std::vector<TopoDS_Shape>& left, std::vector<std::optional<double>>& levels,
                            const BRep_Builder& builder, const TopoDS_Compound& all, bool unfolds, std::vector<Body>& turned,
                            std::vector<TopoDS_Shape>& shown, std::vector<const Body*>& owners) {
    if (!cuts_.breakOuts.empty()) {
        const auto uncut = left;
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            if (StaysWhole(bodies_[i])) {
                left[i] = {};
            }
        }
        auto opened = BrokenOut(std::move(left), cuts_.breakOuts, frame_);
        left = std::move(opened.shapes);
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            if (StaysWhole(bodies_[i])) {
                left[i] = uncut[i];
            }
        }
        out_.breakOutDepths = std::move(opened.depths);
        levels = std::move(opened.levels);
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            for (const auto& face : opened.cuts[i]) {
                out_.cuts.push_back(Outlined(face, frame_, static_cast<int>(i)));
            }
        }
    }
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        if (left[i].IsNull()) {
            continue;
        }
        if (cut_ && !cut_->bent && !left[i].IsSame(bodies_[i].shape)) {
            for (auto& face : CutFaces(left[i], *cut_, frame_, static_cast<int>(i))) {
                out_.cuts.push_back(std::move(face));
            }
        }
        builder.Add(all, left[i]);
        shown.push_back(left[i]);
        owners.push_back(unfolds ? &turned[i] : &bodies_[i]);
        faces_.push_back({left[i], bodies_[i].color});
    }
}

void ViewMaking::AddDetails(bool unfolds, std::map<std::string, const FlatStretch*>& homes, const DrawnLines& drawn,
                            const std::vector<FlatStretch>& flat, const std::vector<TopoDS_Shape>& shown,
                            const std::vector<const Body*>& owners, double slack, const std::vector<Seam>& seams,
                            const StretchOutlines& stretches, std::vector<std::optional<double>>& levels,
                            const TopoDS_Compound& all) {
    for (const auto& body : bodies_) {
        const bool isWhole = cut_ && StaysWhole(body);
        if (isWhole && unfolds) {
            if (const auto home = homes.find(body.id); home != homes.end()) {
                const Body moved{body.id, body.shape.Moved(TopLoc_Location(home->second->motion)), body.edgeIds, body.color, {}};
                AddSourceEdges(moved, frame_, [](const Vec3&) { return true; }, drawn, out_.edges);
                AddSides(moved, frame_, [](const Vec3&) { return true; }, drawn, out_.sides);
            }
            continue;
        }
        if (unfolds) {
            AddTurnedEdges(body, frame_, *cut_->bent, flat, drawn, out_);
            continue;
        }
        const auto isLeft = [this, cut = cut_, isWhole](const Vec3& at) {
            return !cut || isWhole || (cut->bent ? !IsTaken(*cut->bent, at) : Depth(*cut, at) < kSame);
        };
        AddSourceEdges(body, frame_, isLeft, drawn, out_.edges);
        AddSides(body, frame_, isLeft, drawn, out_.sides);
    }
    for (std::size_t i = 0; i < shown.size(); ++i) {
        const auto before = static_cast<std::ptrdiff_t>(out_.holes.size());
        AddCenterLines(shown[i], frame_, drawn, out_);
        AddHoles(shown[i], frame_, out_);
        AddThreads(*owners[i], frame_, out_, before);
    }
    RoundRims(out_);
    AddCenterMarks(out_);
    AddHoleCircles(out_);
    if (!trails_.empty()) {
        AddTrails(trails_, shown, frame_, out_);
        FindBounds(out_);
    }
    MarkOutlines(out_.curves, cuts_.breakOuts, slack);
    if (unfolds) {
        AddSeamCenters(bodies_, frame_, *cut_->bent, flat, drawn, out_);
        HideSeams(*cut_->bent, frame_, seams, slack, out_);
    } else if (cut_ && cut_->bent) {
        HideBends(*cut_->bent, frame_, stretches, slack, out_);
    }
    std::vector<PlacedThread> threads;
    std::vector<PlacedThread> uncut;
    for (const auto* owner : owners) {
        if (StaysWhole(*owner)) {
            uncut.insert(uncut.end(), owner->threads.begin(), owner->threads.end());
            continue;
        }
        threads.insert(threads.end(), owner->threads.begin(), owner->threads.end());
    }
    auto openings = OpeningsOf(cut_, flat, frame_);
    for (std::size_t i = 0; i < cuts_.breakOuts.size() && i < levels.size(); ++i) {
        if (levels[i]) {
            openings.push_back({levels[i], false, [this, outline = OutlineOf(cuts_.breakOuts[i])](const Vec2& at) { return IsInside(outline, at); }});
        }
    }
    out_.threadLines = ThreadLinesOf(threads, all, frame_, openings);
    for (auto& line : uncut.empty() ? std::vector<ThreadLine>{} : ThreadLinesOf(uncut, all, frame_, std::vector<Opening>(1))) {
        out_.threadLines.push_back(std::move(line));
    }
    AddOverlays(cuts_, frame_, out_);
}

} // namespace

/// `faces` gets the shapes that the view shows.
ViewGeometry Compute(const std::vector<Body>& bodies, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts,
                     std::vector<ShadedShape>& faces) {
    return ViewMaking(bodies, trails, frame, cuts, faces).Run();
}

void NoteCuts(ViewPrint& print, const Cuts& cuts) {
    print.Add(cuts.half ? 1.0 : 0.0);
    if (cuts.half) {
        print.Add(cuts.half->at);
        print.Add(cuts.half->toward);
        print.Add(cuts.half->bent ? 1.0 + static_cast<double>(cuts.half->bent->line.size()) : 0.0);
        if (const auto& bent = cuts.half->bent) {
            print.Add(bent->parent);
            print.Add(bent->viewer);
            print.Add(bent->unfolds ? 1.0 : 0.0);
            std::for_each(bent->line.begin(), bent->line.end(), [&](const Vec2& p) { print.Add(p); });
        }
    }
    print.Add(static_cast<double>(cuts.breakOuts.size()));
    for (const auto& breakOut : cuts.breakOuts) {
        print.Add(breakOut.smooth ? 1.0 : 0.0);
        print.Add(breakOut.depth ? 1.0 : 0.0);
        print.Add(breakOut.depth.value_or(0.0));
        print.Add(static_cast<double>(breakOut.outline.size()));
        std::for_each(breakOut.outline.begin(), breakOut.outline.end(), [&](const Vec2& p) { print.Add(p); });
    }
    print.Add(static_cast<double>(cuts.slices.size()));
    for (const auto& slice : cuts.slices) {
        print.Add(slice.at);
        print.Add(slice.normal);
    }
    print.Add(static_cast<double>(cuts.whole.size()));
    std::for_each(cuts.whole.begin(), cuts.whole.end(), [&](const std::string& body) { print.Add(body); });
}

/// Everything of a body that Compute uses, but for its shape. Its color only counts for shading.
void NoteBody(ViewPrint& print, const Body& body) {
    print.Add(body.id);
    print.AddPlace(body.shape);
    print.Add(static_cast<double>(body.edgeIds.size()));
    std::for_each(body.edgeIds.begin(), body.edgeIds.end(), [&](const std::string& edge) { print.Add(edge); });
    print.Add(static_cast<double>(body.threads.size()));
    for (const auto& t : body.threads) {
        print.Add(t.name);
        for (const auto& v : {t.at, t.along, t.from, t.to}) {
            print.Add(v);
        }
        for (const double value : {t.diameter, t.length, t.depth, t.other, t.pitch, t.isHole ? 1.0 : 0.0, t.isCut ? 1.0 : 0.0, t.stops ? 1.0 : 0.0}) {
            print.Add(value);
        }
    }
}

/// The edges of a flat pattern get names of their own. The names hold the number of edges, so that a
/// dimension on a part that has changed is lost rather than on another edge.
ViewGeometry Unfolded(const FlatSheet& sheet) {
    ViewGeometry out;
    const auto addEdge = [&](const Curve& curve, const std::string& name) {
        SourceEdge edge;
        edge.body = sheet.body;
        edge.edge = name;
        edge.points = curve.points;
        edge.start = curve.points.front();
        edge.end = curve.points.back();
        edge.middle = curve.points.size() > 2 ? curve.points[curve.points.size() / 2] : Middle(edge.start, edge.end);
        edge.visible = true;
        if (curve.kind == Curve::Kind::Line) {
            edge.kind = SourceEdge::Kind::Line;
            edge.points = {edge.start, edge.middle, edge.end};
        } else if (curve.kind == Curve::Kind::Arc) {
            edge.kind = SourceEdge::Kind::Circle;
            edge.center = curve.center;
            edge.radius = curve.radius;
            edge.sweep = curve.sweep;
        }
        out.edges.push_back(std::move(edge));
    };
    const std::string count = "/" + std::to_string(sheet.outline.size());
    for (std::size_t i = 0; i < sheet.outline.size(); ++i) {
        const auto& curve = sheet.outline[i];
        out.curves.push_back({curve, LineClass::Visible});
        addEdge(curve, "flat " + std::to_string(i + 1) + count);
        if (curve.kind == Curve::Kind::Arc && curve.sweep > 2.0 * kPi - 1.0e-6) {
            out.holes.push_back({curve.center, 2.0 * curve.radius});
        }
    }
    FindBounds(out);
    for (std::size_t i = 0; i < sheet.forms.size(); ++i) {
        out.curves.push_back({sheet.forms[i], LineClass::Tangent});
        addEdge(sheet.forms[i], "form " + std::to_string(i + 1) + "/" + std::to_string(sheet.forms.size()));
    }
    for (const auto& bend : sheet.bends) {
        for (std::size_t i = 0; i < bend.lines.size(); ++i) {
            const Curve line = Line(bend.lines[i].first, bend.lines[i].second);
            out.curves.push_back({line, LineClass::Bend});
            addEdge(line, bend.id + " " + std::to_string(i + 1) + "/" + std::to_string(bend.lines.size()));
        }
    }
    out.bends = sheet.bends;
    out.punches = sheet.punches;
    AddCenterMarks(out);
    return out;
}

/// Keeps what lies in a circle or a rectangle, for a detail view or a cropped one.
ViewGeometry Clip(const ViewGeometry& parent, const Region& region) {
    ViewGeometry out;
    out.error = parent.error;
    out.cuts = parent.cuts;
    out.breakOutDepths = parent.breakOutDepths;
    out.threads = parent.threads;
    out.clips = parent.clips;
    out.clips.push_back(region);
    const auto inside = [&](const Vec2& p) { return region.Contains(p, kSame); };
    const auto clip = [&](const Curve& curve, const auto& add) {
        const auto& points = curve.points;
        if (curve.kind != Curve::Kind::Line && std::all_of(points.begin(), points.end(), inside)) {
            add(curve);
            return;
        }
        Curve piece;
        piece.kind = curve.kind == Curve::Kind::Line ? Curve::Kind::Line : Curve::Kind::Polyline;
        const auto flush = [&] {
            if (piece.points.size() >= 2) {
                add(piece);
            }
            piece.points.clear();
        };
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec2 way = Sub(points[i + 1], points[i]);
            const auto [t0, t1] = region.Inside(points[i], points[i + 1]);
            if (t1 <= t0) {
                flush();
                continue;
            }
            if (t0 > 0.0 || piece.points.empty()) {
                flush();
                piece.points.push_back(Add(points[i], Mul(way, t0)));
            }
            piece.points.push_back(Add(points[i], Mul(way, t1)));
            if (t1 < 1.0) {
                flush();
            }
        }
        flush();
    };
    for (const auto& drawn : parent.curves) {
        clip(drawn.curve, [&](const Curve& piece) { out.curves.push_back({piece, drawn.line}); });
    }
    for (const auto& line : parent.threadLines) {
        clip(line.curve, [&](const Curve& piece) { out.threadLines.push_back({piece, line.kind, line.hidden}); });
    }
    for (auto edge : parent.edges) {
        const bool any = std::any_of(edge.points.begin(), edge.points.end(), inside);
        edge.visible = edge.visible && any;
        edge.hidden = edge.hidden && any;
        out.edges.push_back(std::move(edge));
    }
    for (auto side : parent.sides) {
        const bool any = std::any_of(side.points.begin(), side.points.end(), inside);
        side.visible = side.visible && any;
        side.hidden = side.hidden && any;
        out.sides.push_back(std::move(side));
    }
    std::copy_if(parent.labels.begin(), parent.labels.end(), std::back_inserter(out.labels), [&](const BuildingLabel& label) { return inside(label.at); });
    out.holeCircles = parent.holeCircles;
    for (const auto& [from, to] : {std::pair{&parent.marks, &out.marks}, std::pair{&parent.arcMarks, &out.arcMarks}}) {
        for (const auto& mark : *from) {
            if (inside(mark.at) && (!region.round || mark.radius < Distance(region.from, region.to))) {
                to->push_back(mark);
            }
        }
    }
    for (const auto& line : parent.centerLines) {
        if (region.round) {
            if (inside(line.from) && inside(line.to)) {
                out.centerLines.push_back(line);
            }
        } else if (const auto [t0, t1] = region.Inside(line.from, line.to); t0 < t1) {
            const Vec2 way = Sub(line.to, line.from);
            out.centerLines.push_back({Add(line.from, Mul(way, t0)), Add(line.from, Mul(way, t1)), line.hidden, line.radius});
        }
    }
    for (const auto& size : parent.sizes) {
        if (inside(size.places[0].first) && (size.isCircle || inside(size.places[1].first))) {
            out.sizes.push_back(size);
        }
    }
    for (const auto& hole : parent.holes) {
        if (inside(hole.at)) {
            out.holes.push_back(hole);
        }
    }
    out.low = region.Low();
    out.high = region.High();
    return out;
}

std::string Key(const Frame& frame, const Cuts& cuts) {
    std::ostringstream key;
    key.precision(12);
    const auto add = [&key](const Vec3& v) { key << v.x << ' ' << v.y << ' ' << v.z << ' '; };
    add(frame.right);
    add(frame.up);
    if (cuts.half) {
        add(cuts.half->at);
        add(cuts.half->toward);
        if (cuts.half->bent) {
            key << (cuts.half->bent->unfolds ? "flat " : "bent ");
            for (const auto& p : cuts.half->bent->line) {
                key << p.u << ',' << p.v << ' ';
            }
        }
    }
    for (const auto& breakOut : cuts.breakOuts) {
        key << "out " << breakOut.smooth << ' ';
        if (breakOut.depth) {
            key << *breakOut.depth << ' ';
        }
        for (const auto& p : breakOut.outline) {
            key << p.u << ',' << p.v << ' ';
        }
    }
    for (const auto& plane : cuts.slices) {
        key << "slice ";
        add(plane.at);
        add(plane.normal);
    }
    for (const auto& overlay : cuts.overlays) {
        key << "over " << overlay.get() << ' ';
    }
    for (const auto& body : cuts.whole) {
        key << "whole " << body << ' ';
    }
    return key.str();
}

} // namespace spark3d::drawing::detail
