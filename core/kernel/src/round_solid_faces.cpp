#include "round_solid_parts.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <Precision.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Vec2d.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <tuple>
#include <utility>
#include <vector>

// The faces.
namespace spark3d::kernel::round_solid {

TopoDS_Vertex RoundBuilder::VertexAt(const gp_Pnt& p, double tolerance) const {
    TopoDS_Vertex vertex;
    builder_.MakeVertex(vertex, p, std::max(tolerance, Precision::Confusion()));
    return vertex;
}

const TopoDS_Vertex& RoundBuilder::CornerVertex(Index p) {
    if (vertices_[p].IsNull()) {
        vertices_[p] = VertexAt(points_[p], 0.0);
    }
    return vertices_[p];
}

void RoundBuilder::Cut(SharedRun& run) {
    std::sort(run.breaks.begin(), run.breaks.end());
    std::vector<double> places;
    for (const double at : run.breaks) {
        if (places.empty() || run.curve->Value(at).Distance(run.curve->Value(places.back())) > tolerance_) {
            places.push_back(at);
        }
    }
    std::vector<std::pair<double, TopoDS_Vertex>> ends;
    const double tolerance = std::max(1.05 * run.deviation, Precision::Confusion());
    for (const double at : places) {
        ends.emplace_back(at, VertexAt(run.curve->Value(at), tolerance));
    }
    if (run.closed) {
        if (ends.empty()) {
            ends.emplace_back(run.first, VertexAt(run.curve->Value(run.first), tolerance));
        }
        ends.emplace_back(ends.front().first + run.last - run.first, ends.front().second);
    } else {
        ends.insert(ends.begin(), {run.first, CornerVertex(mesh_.From(run.halves.front()))});
        ends.emplace_back(run.last, CornerVertex(mesh_.To(run.halves.back())));
    }
    for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
        Piece piece;
        std::tie(piece.first, piece.from) = ends[i];
        std::tie(piece.last, piece.to) = ends[i + 1];
        builder_.MakeEdge(piece.edge, run.curve, tolerance);
        builder_.Add(piece.edge, piece.from.Oriented(TopAbs_FORWARD));
        builder_.Add(piece.edge, piece.to.Oriented(TopAbs_REVERSED));
        builder_.Range(piece.edge, piece.first, piece.last);
        for (const auto& [vertex, at] : {std::pair{piece.from, piece.first}, {piece.to, piece.last}}) {
            double reach = std::max(tolerance, 1.05 * BRep_Tool::Pnt(vertex).Distance(run.curve->Value(at)));
            for (const Index region : run.regions) {
                reach = std::max(reach, 1.05 * DistanceTo(region, BRep_Tool::Pnt(vertex)));
            }
            builder_.UpdateVertex(vertex, reach);
        }
        run.pieces.push_back(std::move(piece));
    }
}

std::vector<OrientedPiece> RoundBuilder::PiecesOf(const Loop& loop) const {
    std::vector<OrientedPiece> pieces;
    for (const auto& [run, forward] : loop) {
        const auto& all = runs_[run].pieces;
        for (std::size_t i = 0; i < all.size(); ++i) {
            pieces.push_back({&all[forward ? i : all.size() - 1 - i], forward});
        }
    }
    return pieces;
}

TopoDS_Face RoundBuilder::FlatFace(std::size_t index) {
    const FlatRegion& region = regions_.flats[index];
    TopoDS_Face face;
    builder_.MakeFace(face, new Geom_Plane(region.origin, gp_Dir(region.normal)), Precision::Confusion());
    for (const auto& loop : loopsOf_[index]) {
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        for (const auto& [piece, forward] : PiecesOf(loop)) {
            builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
        }
        wire.Closed(true);
        builder_.Add(face, wire);
    }
    return face;
}

std::pair<double, double> RoundBuilder::LayOut(const Piece& piece, bool forward, std::pair<double, double> start, const Layout& layout,
                                               const Handle(Geom_Surface) & surface, std::vector<gp_Pnt2d>& outline) {
    constexpr int kFirstCount = 32;
    constexpr int kMostCount = 256;
    const auto from = start;
    const std::size_t before = outline.size();
    for (int count = kFirstCount;; count *= 2) {
        start = from;
        outline.resize(before);
        if (LayOutWith(count, count == kMostCount, piece, forward, start, layout, surface, outline)) {
            return start;
        }
    }
}

bool RoundBuilder::LayOutWith(int count, bool isLast, const Piece& piece, bool forward, std::pair<double, double>& start, const Layout& layout,
                              const Handle(Geom_Surface) & surface, std::vector<gp_Pnt2d>& outline) {
    double first = 0.0;
    double last = 0.0;
    const Handle(Geom_Curve) curve = BRep_Tool::Curve(piece.edge, first, last);
    std::vector<gp_Pnt2d> places(count + 1);
    double away = 0.0; // How far the edge is from the surface anyway
    for (int i = 0; i <= count; ++i) {
        const int at = forward ? i : count - i;
        const double t = piece.first + (piece.last - piece.first) * at / count;
        const gp_Pnt spot = curve->Value(t);
        away = std::max(away, std::abs(layout.surface.Distance(spot)));
        auto [u, v] = layout.surface.Coordinates(spot);
        u = layout.surface.Turns(0) ? Unwrapped(u, start.first) : u;
        v = layout.surface.Turns(1) ? Unwrapped(v, start.second) : v;
        start = {u, v};
        places[static_cast<std::size_t>(at)] = {u, v};
        outline.emplace_back(u, v);
    }
    const double length = piece.last - piece.first;
    const gp_Vec2d along = gp_Vec2d(places.front(), places.back()) / length;
    Handle(Geom2d_Curve) flat;
    double deviation = 0.0;
    const auto measure = [&]() {
        deviation = 0.0;
        for (int i = 0; i <= 4 * count; ++i) {
            const double t = piece.first + length * i / (4 * count);
            const gp_Pnt2d uv = flat->Value(t);
            deviation = std::max(deviation, surface->Value(uv.X(), uv.Y()).Distance(curve->Value(t)));
        }
    };
    if (std::abs(along.Magnitude() - 1.0) < 1.0e-5) {
        const gp_Dir2d direction(along);
        const gp_Pnt2d middle((places.front().X() + places.back().X()) / 2.0, (places.front().Y() + places.back().Y()) / 2.0);
        flat = new Geom2d_Line(middle.Translated(gp_Vec2d(direction) * (-0.5 * (piece.first + piece.last))), direction);
        measure();
    }
    if (flat.IsNull() || deviation > std::max(0.2 * tolerance_, 1.01 * away)) {
        const Handle(NCollection_HArray1<gp_Pnt2d>) through = new NCollection_HArray1<gp_Pnt2d>(1, count + 1);
        const Handle(NCollection_HArray1<double>) at = new NCollection_HArray1<double>(1, count + 1);
        for (int i = 0; i <= count; ++i) {
            through->SetValue(i + 1, places[static_cast<std::size_t>(i)]);
            at->SetValue(i + 1, piece.first + length * i / count);
        }
        Geom2dAPI_Interpolate spline(through, at, false, 1.0e-9);
        spline.Perform();
        if (!spline.IsDone()) {
            return true;
        }
        flat = spline.Curve();
        measure();
        if (deviation > std::max(0.1 * tolerance_, 1.01 * away) && !isLast) {
            return false;
        }
    }
    builder_.UpdateEdge(piece.edge, flat, surface, TopLoc_Location(), std::max(2.0 * deviation, Precision::Confusion()));
    return true;
}

TopoDS_Face RoundBuilder::RoundFace(std::size_t index, const Layout& layout) {
    const RoundRegion& region = regions_.rounds[index];
    const Handle(Geom_Surface) surface = layout.surface.Make();
    TopoDS_Face face;
    if (layout.full) {
        face = BRepBuilderAPI_MakeFace(surface, Precision::Confusion()).Face();
    } else {
        builder_.MakeFace(face, surface, Precision::Confusion());
        std::vector<char> done(layout.loops.size(), 0);
        std::array<double, 2> low{-1.0e100, -1.0e100};
        std::array<double, 2> high{1.0e100, 1.0e100};
        if (layout.hasSeam) {
            AddSeamed(face, layout, surface);
            for (const auto& end : layout.ends) {
                if (end.loop) {
                    done[*end.loop] = 1;
                }
            }
            const auto k = static_cast<std::size_t>(layout.around);
            low[k] = layout.seam;
            high[k] = layout.seam + kTurn;
        } else if (!AddOuter(face, layout, surface, done, low, high)) {
            bad_[flatCount_ + index] = 1;
            return face;
        }
        for (std::size_t i = 0; i < done.size(); ++i) {
            if (done[i] == 0) {
                AddHole(face, layout, surface, layout.loops[i], low, high);
            }
        }
    }
    if (region.inward) {
        face.Reverse();
    }
    return face;
}

void RoundBuilder::AddWire(TopoDS_Face& face, const std::vector<OrientedPiece>& pieces) const {
    TopoDS_Wire wire;
    builder_.MakeWire(wire);
    for (const auto& [piece, forward] : pieces) {
        builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
    }
    wire.Closed(true);
    builder_.Add(face, wire);
}

std::vector<gp_Pnt2d> RoundBuilder::OutlineOf(const Layout& layout, const std::vector<OrientedPiece>& pieces) const {
    std::vector<gp_Pnt2d> outline;
    for (const auto& [piece, forward] : pieces) {
        double first = 0.0;
        double last = 0.0;
        const Handle(Geom_Curve) curve = BRep_Tool::Curve(piece->edge, first, last);
        for (int i = 0; i <= 32; ++i) {
            const double t = forward ? first + (last - first) * i / 32 : last - (last - first) * i / 32;
            auto [u, v] = layout.surface.Coordinates(curve->Value(t));
            if (!outline.empty()) {
                u = layout.surface.Turns(0) ? Unwrapped(u, outline.back().X()) : u;
                v = layout.surface.Turns(1) ? Unwrapped(v, outline.back().Y()) : v;
            }
            outline.emplace_back(u, v);
        }
    }
    return outline;
}

bool RoundBuilder::AddOuter(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface, std::vector<char>& done,
                            std::array<double, 2>& low, std::array<double, 2>& high) {
    for (std::size_t i = 0; i < layout.loops.size(); ++i) {
        const auto pieces = PiecesOf(layout.loops[i]);
        const auto outline = OutlineOf(layout, pieces);
        double area = 0.0;
        for (std::size_t p = 0; p < outline.size(); ++p) {
            const auto& a = outline[p];
            const auto& b = outline[(p + 1) % outline.size()];
            area += (a.X() - outline[0].X()) * (b.Y() - outline[0].Y()) - (b.X() - outline[0].X()) * (a.Y() - outline[0].Y());
        }
        if (area <= 0.0) {
            continue;
        }
        std::pair<double, double> at{outline.front().X(), outline.front().Y()};
        std::vector<gp_Pnt2d> laid;
        for (const auto& [piece, forward] : pieces) {
            at = LayOut(*piece, forward, at, layout, surface, laid);
        }
        low = {1.0e100, 1.0e100};
        high = {-1.0e100, -1.0e100};
        for (const auto& p : laid) {
            low = {std::min(low[0], p.X()), std::min(low[1], p.Y())};
            high = {std::max(high[0], p.X()), std::max(high[1], p.Y())};
        }
        AddWire(face, pieces);
        done[i] = 1;
        return true;
    }
    return false;
}

void RoundBuilder::AddHole(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface, const Loop& loop,
                           const std::array<double, 2>& low, const std::array<double, 2>& high) {
    const auto pieces = PiecesOf(loop);
    const auto outline = OutlineOf(layout, pieces);
    gp_XY middle;
    for (const auto& p : outline) {
        middle += p.XY() / static_cast<double>(outline.size());
    }
    // Into the part of the layout that the outer outline covers
    const auto shift = [&](std::size_t k, double value) {
        return layout.surface.Turns(k) && low[k] > -1.0e99 ? Unwrapped(value, 0.5 * (low[k] + high[k])) - value : 0.0;
    };
    std::pair<double, double> at{outline.front().X() + shift(0, middle.X()), outline.front().Y() + shift(1, middle.Y())};
    std::vector<gp_Pnt2d> laid;
    for (const auto& [piece, forward] : pieces) {
        at = LayOut(*piece, forward, at, layout, surface, laid);
    }
    AddWire(face, pieces);
}

void RoundBuilder::AddSeamed(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface) {
    TopoDS_Wire wire;
    builder_.MakeWire(wire);
    const int k = layout.around;
    const auto place = [k](double around, double along) { return k == 0 ? std::pair{around, along} : std::pair{along, around}; };
    const auto alongOf = [k](const std::pair<double, double>& at) { return k == 0 ? at.second : at.first; };
    std::array<TopoDS_Vertex, 2> corners;
    std::array<double, 2> along{};
    for (std::size_t e = 0; e < 2; ++e) {
        const auto& end = layout.ends[e];
        if (!end.loop) {
            along[e] = end.pole;
            continue;
        }
        auto pieces = PiecesOf(layout.loops[*end.loop]);
        const gp_Pnt wanted = end.corner != kNone ? points_[end.corner] : runs_[end.run].curve->Value(*end.at);
        const auto first = std::min_element(pieces.begin(), pieces.end(), [&](const auto& a, const auto& b) {
            return BRep_Tool::Pnt(a.Start()).Distance(wanted) < BRep_Tool::Pnt(b.Start()).Distance(wanted);
        });
        std::rotate(pieces.begin(), first, pieces.end());
        corners[e] = pieces.front().Start();
        const auto on = layout.surface.Coordinates(BRep_Tool::Pnt(corners[e]));
        along[e] = alongOf(on);
        if (layout.surface.kind == Kind::Torus && e == 1) {
            // The face lies above the loop that turns forward, or below it when the seam goes the other way.
            along[1] = Unwrapped(along[1], along[0] + (k == 0 ? 1.0 : -1.0) * std::numbers::pi);
        }
        std::pair<double, double> at = place(layout.seam + (e == 0 ? 0.0 : kTurn), along[e]);
        std::vector<gp_Pnt2d> laid;
        for (const auto& [piece, forward] : pieces) {
            at = LayOut(*piece, forward, at, layout, surface, laid);
            builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
        }
    }
    for (std::size_t e = 0; e < 2; ++e) {
        if (layout.ends[e].loop) {
            continue;
        }
        corners[e] = VertexAt(surface->Value(layout.seam, along[e]), Precision::Confusion());
        TopoDS_Edge pole;
        builder_.MakeEdge(pole);
        builder_.UpdateEdge(pole, new Geom2d_Line(gp_Pnt2d(0.0, along[e]), gp_Dir2d(1.0, 0.0)), surface, TopLoc_Location(),
                            Precision::Confusion());
        builder_.Add(pole, corners[e].Oriented(TopAbs_FORWARD));
        builder_.Add(pole, corners[e].Oriented(TopAbs_REVERSED));
        builder_.Range(pole, layout.seam, layout.seam + kTurn);
        builder_.Degenerated(pole, true);
        builder_.Add(wire, pole.Oriented(e == 0 ? TopAbs_FORWARD : TopAbs_REVERSED));
    }
    Handle(Geom_Curve) line = k == 0 ? surface->UIso(layout.seam) : surface->VIso(layout.seam);
    if (const auto trimmed = Handle(Geom_TrimmedCurve)::DownCast(line); !trimmed.IsNull()) {
        line = trimmed->BasisCurve();
    }
    const bool up = along[1] > along[0];
    const double bottom = std::min(along[0], along[1]);
    const double top = std::max(along[0], along[1]);
    TopoDS_Edge seam;
    builder_.MakeEdge(seam, line, Precision::Confusion());
    const auto flat = [&](double around) -> Handle(Geom2d_Curve) {
        return k == 0 ? new Geom2d_Line(gp_Pnt2d(around, 0.0), gp_Dir2d(0.0, 1.0))
                      : new Geom2d_Line(gp_Pnt2d(0.0, around), gp_Dir2d(1.0, 0.0));
    };
    const auto near = flat(layout.seam);
    const auto far = flat(layout.seam + kTurn);
    builder_.UpdateEdge(seam, up ? far : near, up ? near : far, surface, TopLoc_Location(), Precision::Confusion());
    builder_.Continuity(seam, surface, surface, TopLoc_Location(), TopLoc_Location(), GeomAbs_CN);
    builder_.Add(seam, corners[up ? 0 : 1].Oriented(TopAbs_FORWARD));
    builder_.Add(seam, corners[up ? 1 : 0].Oriented(TopAbs_REVERSED));
    builder_.Range(seam, bottom, top);
    for (std::size_t e = 0; e < 2; ++e) {
        builder_.UpdateVertex(corners[e], std::max(BRep_Tool::Tolerance(corners[e]),
                                                   1.05 * BRep_Tool::Pnt(corners[e]).Distance(line->Value(along[e]))));
    }
    builder_.Add(wire, seam.Oriented(up ? TopAbs_FORWARD : TopAbs_REVERSED));
    builder_.Add(wire, seam.Oriented(up ? TopAbs_REVERSED : TopAbs_FORWARD));
    wire.Closed(true);
    builder_.Add(face, wire);
}

} // namespace spark3d::kernel::round_solid
