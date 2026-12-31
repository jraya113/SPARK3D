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

/// `faces` gets the shapes that the view shows.
ViewGeometry Compute(const std::vector<Body>& bodies, const std::vector<Trail>& trails, const Frame& frame, const Cuts& cuts,
                     std::vector<ShadedShape>& faces) {
    ViewGeometry out;
    const Cut* cut = cuts.half ? &*cuts.half : nullptr;
    try {
        if (!cuts.slices.empty()) {
            ComputeSlices(bodies, frame, cuts.slices, out, faces);
            return out;
        }
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        std::vector<TopoDS_Shape> left;
        StretchOutlines stretches;
        const bool unfolds = cut && cut->bent && cut->bent->unfolds;
        const auto flat = unfolds ? FlatStretches(*cut->bent) : std::vector<FlatStretch>{};
        std::vector<Seam> seams(flat.empty() ? 0 : flat.size() - 1);
        for (std::size_t i = 0; i < seams.size(); ++i) {
            seams[i].at = flat[i].to;
            seams[i].isOpen = flat[i].isWhole != flat[i + 1].isWhole;
        }
        std::vector<Body> turned; // Threads turn together with what they are on.
        const auto staysWhole = [&](const Body& body) { return cuts.whole.contains(body.id); };
        const auto isAnyLeft = [](const TopoDS_Shape& shape) { return !shape.IsNull() && TopExp_Explorer(shape, TopAbs_FACE).More(); };
        std::map<std::string, const FlatStretch*> homes; // Where a section that is turned flat shows a whole body
        for (const auto& body : bodies) {
            // A whole body is there when the section would show any of it.
            if (cut && staysWhole(body) && !unfolds) {
                left.push_back(isAnyLeft(cut->bent ? CutAlong(body.shape, *cut->bent).shape : Halved(body.shape, *cut, frame)) ? body.shape : TopoDS_Shape());
                continue;
            }
            if (cut && staysWhole(body)) {
                Bnd_Box bounds;
                BRepBndLib::Add(body.shape, bounds);
                const gp_Pnt middle = bounds.IsVoid() ? gp_Pnt() : gp_Pnt(0.5 * (bounds.CornerMin().XYZ() + bounds.CornerMax().XYZ()));
                const FlatStretch* home = nullptr;
                for (const auto& stretch : flat) {
                    const double along = AlongFlat(*cut->bent, From(middle.Transformed(stretch.motion)));
                    const bool holdsMiddle = along >= stretch.from - kSame && along <= stretch.to + kSame;
                    if ((!home || holdsMiddle) && isAnyLeft(PieceOf(body.shape, *cut->bent, stretch))) {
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
                left.push_back(TurnedFlat(body, *cut, flat, frame, static_cast<int>(left.size()), seams, out.cuts));
                turned.push_back({body.id, {}, {}, body.color, {}});
                for (const auto& thread : body.threads) {
                    for (const auto& stretch : flat) {
                        auto moved = thread;
                        moved.Move(stretch.motion);
                        if (Shows(*cut->bent, {{}, {}, stretch.from, stretch.to, stretch.openStart, stretch.openEnd, true, {}}, moved.Middle())) {
                            turned.back().threads.push_back(std::move(moved));
                            break;
                        }
                    }
                }
                continue;
            }
            if (cut && cut->bent) {
                auto result = CutAlong(body.shape, *cut->bent);
                left.push_back(std::move(result.shape));
                stretches.resize(result.faces.size());
                for (std::size_t i = 0; i < result.faces.size(); ++i) {
                    for (const auto& face : result.faces[i]) {
                        auto outlined = Outlined(face, frame, static_cast<int>(left.size()) - 1);
                        stretches[i].insert(stretches[i].end(), outlined.outline.begin(), outlined.outline.end());
                        if (IsFacing(face, frame)) {
                            out.cuts.push_back(std::move(outlined));
                        }
                    }
                }
                continue;
            }
            left.push_back(cut ? Halved(body.shape, *cut, frame) : body.shape);
        }
        std::vector<std::optional<double>> levels;
        if (!cuts.breakOuts.empty()) {
            const auto uncut = left;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                if (staysWhole(bodies[i])) {
                    left[i] = {};
                }
            }
            auto opened = BrokenOut(std::move(left), cuts.breakOuts, frame);
            left = std::move(opened.shapes);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                if (staysWhole(bodies[i])) {
                    left[i] = uncut[i];
                }
            }
            out.breakOutDepths = std::move(opened.depths);
            levels = std::move(opened.levels);
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                for (const auto& face : opened.cuts[i]) {
                    out.cuts.push_back(Outlined(face, frame, static_cast<int>(i)));
                }
            }
        }
        std::vector<TopoDS_Shape> shown;
        std::vector<const Body*> owners;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            if (left[i].IsNull()) {
                continue;
            }
            if (cut && !cut->bent && !left[i].IsSame(bodies[i].shape)) {
                for (auto& face : CutFaces(left[i], *cut, frame, static_cast<int>(i))) {
                    out.cuts.push_back(std::move(face));
                }
            }
            builder.Add(all, left[i]);
            shown.push_back(left[i]);
            owners.push_back(unfolds ? &turned[i] : &bodies[i]);
            faces.push_back({left[i], bodies[i].color});
        }
        if (shown.empty()) {
            out.error = cut ? "The cutting line does not leave anything to see" : "There is no body to see";
            return out;
        }
        const double slack = AddLines(all, frame, out);
        FindBounds(out);

        const DrawnLines drawn(out.curves, slack);
        for (const auto& body : bodies) {
            const bool isWhole = cut && staysWhole(body);
            if (isWhole && unfolds) {
                if (const auto home = homes.find(body.id); home != homes.end()) {
                    const Body moved{body.id, body.shape.Moved(TopLoc_Location(home->second->motion)), body.edgeIds, body.color, {}};
                    AddSourceEdges(moved, frame, [](const Vec3&) { return true; }, drawn, out.edges);
                    AddSides(moved, frame, [](const Vec3&) { return true; }, drawn, out.sides);
                }
                continue;
            }
            if (unfolds) {
                AddTurnedEdges(body, frame, *cut->bent, flat, drawn, out);
                continue;
            }
            const auto isLeft = [cut, isWhole](const Vec3& at) { return !cut || isWhole || (cut->bent ? !IsTaken(*cut->bent, at) : Depth(*cut, at) < kSame); };
            AddSourceEdges(body, frame, isLeft, drawn, out.edges);
            AddSides(body, frame, isLeft, drawn, out.sides);
        }
        for (std::size_t i = 0; i < shown.size(); ++i) {
            const auto before = static_cast<std::ptrdiff_t>(out.holes.size());
            AddCenterLines(shown[i], frame, drawn, out);
            AddHoles(shown[i], frame, out);
            AddThreads(*owners[i], frame, out, before);
        }
        RoundRims(out);
        AddCenterMarks(out);
        AddHoleCircles(out);
        if (!trails.empty()) {
            AddTrails(trails, shown, frame, out);
            FindBounds(out);
        }
        MarkOutlines(out.curves, cuts.breakOuts, slack);
        if (unfolds) {
            AddSeamCenters(bodies, frame, *cut->bent, flat, drawn, out);
            HideSeams(*cut->bent, frame, seams, slack, out);
        } else if (cut && cut->bent) {
            HideBends(*cut->bent, frame, stretches, slack, out);
        }
        std::vector<PlacedThread> threads;
        std::vector<PlacedThread> uncut;
        for (const auto* owner : owners) {
            if (staysWhole(*owner)) {
                uncut.insert(uncut.end(), owner->threads.begin(), owner->threads.end());
                continue;
            }
            threads.insert(threads.end(), owner->threads.begin(), owner->threads.end());
        }
        auto openings = OpeningsOf(cut, flat, frame);
        for (std::size_t i = 0; i < cuts.breakOuts.size() && i < levels.size(); ++i) {
            if (levels[i]) {
                openings.push_back({levels[i], false, [outline = OutlineOf(cuts.breakOuts[i])](const Vec2& at) { return IsInside(outline, at); }});
            }
        }
        out.threadLines = ThreadLinesOf(threads, all, frame, openings);
        for (auto& line : uncut.empty() ? std::vector<ThreadLine>{} : ThreadLinesOf(uncut, all, frame, std::vector<Opening>(1))) {
            out.threadLines.push_back(std::move(line));
        }
        AddOverlays(cuts, frame, out);
    } catch (const Standard_Failure& failure) {
        out = {};
        out.error = std::string("This view could not be drawn: ") + failure.what();
    }
    return out;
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
