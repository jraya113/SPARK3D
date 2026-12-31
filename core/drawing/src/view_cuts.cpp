#include "view_parts.hpp"

#include "bent_section.hpp"
#include "cut_views.hpp"
#include "shading.hpp"
#include "thread_lines.hpp"
#include "vec.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

double Depth(const Cut& cut, const Vec3& point) {
    return Dot(cut.toward, Add(point, Mul(cut.at, -1.0)));
}

/// Takes the part of a body in front of the cutting plane away. Null when nothing is left.
TopoDS_Shape Halved(const TopoDS_Shape& body, const Cut& cut, const Frame& frame) {
    Bnd_Box bounds;
    BRepBndLib::Add(body, bounds);
    if (bounds.IsVoid()) {
        return body;
    }
    double x0 = 0.0, y0 = 0.0, z0 = 0.0, x1 = 0.0, y1 = 0.0, z1 = 0.0;
    bounds.Get(x0, y0, z0, x1, y1, z1);
    double nearest = std::numeric_limits<double>::max();
    double farthest = std::numeric_limits<double>::lowest();
    for (const double x : {x0, x1}) {
        for (const double y : {y0, y1}) {
            for (const double z : {z0, z1}) {
                const double depth = Depth(cut, {x, y, z});
                nearest = std::min(nearest, depth);
                farthest = std::max(farthest, depth);
            }
        }
    }
    if (farthest <= 1.0e-6) {
        return body;
    }
    if (nearest >= -1.0e-6) {
        return {};
    }
    const Vec3 middle{0.5 * (x0 + x1), 0.5 * (y0 + y1), 0.5 * (z0 + z1)};
    const double reach = 1.0 + std::hypot(x1 - x0, y1 - y0, z1 - z0);
    const Vec3 foot = Add(middle, Mul(cut.toward, -Depth(cut, middle)));
    const Vec3 corner = Add(foot, Add(Mul(frame.right, -reach), Mul(frame.up, -reach)));
    const TopoDS_Shape tool =
        BRepPrimAPI_MakeBox(gp_Ax2(Point(corner), Direction(cut.toward), Direction(frame.right)), 2.0 * reach,
                            2.0 * reach, 2.0 * reach)
            .Shape();
    BRepAlgoAPI_Cut halved(body, tool);
    if (!halved.IsDone() || halved.HasErrors()) {
        throw Standard_Failure("the model could not be cut here");
    }
    return halved.Shape();
}

CutFace Outlined(const TopoDS_Shape& face, const Frame& frame, int body) {
    CutFace found;
    found.body = body;
    for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
        if (BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const auto points = Sample(BRepAdaptor_Curve(edge));
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            found.outline.emplace_back(Project(frame, From(points[i])), Project(frame, From(points[i + 1])));
        }
    }
    return found;
}

std::vector<CutFace> CutFaces(const TopoDS_Shape& halved, const Cut& cut, const Frame& frame, int body) {
    std::vector<CutFace> out;
    for (TopExp_Explorer it(halved, TopAbs_FACE); it.More(); it.Next()) {
        const TopoDS_Face& face = TopoDS::Face(it.Current());
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        const gp_Pln plane = surface.Plane();
        if (std::abs(Dot(From(plane.Axis().Direction()), cut.toward)) < 1.0 - 1.0e-9 ||
            std::abs(Depth(cut, From(plane.Location()))) > 1.0e-6) {
            continue;
        }
        out.push_back(Outlined(face, frame, body));
    }
    return out;
}

/// Only the cut faces, without anything in front of them or behind them.
void ComputeSlices(const std::vector<Body>& bodies, const Frame& frame, const std::vector<SlicePlane>& planes, ViewGeometry& out,
                   std::vector<ShadedShape>& faces) {
    struct Box {
        Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Vec2 high{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
    };
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    std::vector<Box> boxes(planes.size());
    std::vector<std::vector<CutFace>> cuts(planes.size());
    for (std::size_t n = 0; n < planes.size(); ++n) {
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            for (const auto& face : Sliced(bodies[i].shape, planes[n])) {
                builder.Add(all, face);
                faces.push_back({face, bodies[i].color});
                cuts[n].push_back(Outlined(face, frame, static_cast<int>(i)));
                for (const auto& [from, to] : cuts[n].back().outline) {
                    boxes[n].low = {std::min(boxes[n].low.u, from.u), std::min(boxes[n].low.v, from.v)};
                    boxes[n].high = {std::max(boxes[n].high.u, from.u), std::max(boxes[n].high.v, from.v)};
                }
            }
        }
    }
    if (faces.empty()) {
        out.error = "The slicing lines do not meet the model";
        return;
    }
    AddLines(all, frame, out);
    FindBounds(out);
    const Vec3 toward = TowardViewer(frame);
    for (std::size_t n = 0; n < planes.size(); ++n) {
        // The hatching of two slices on top of each other could not be told apart.
        bool isFree = std::abs(Dot(planes[n].normal, toward)) > 1.0e-3;
        for (std::size_t other = 0; other < planes.size() && isFree; ++other) {
            isFree = other == n || boxes[other].low.u >= boxes[n].high.u || boxes[other].high.u <= boxes[n].low.u ||
                     boxes[other].low.v >= boxes[n].high.v || boxes[other].high.v <= boxes[n].low.v;
        }
        if (isFree) {
            std::move(cuts[n].begin(), cuts[n].end(), std::back_inserter(out.cuts));
        }
    }
}

/// Whether the viewer looks at this flat face, rather than along it.
bool IsFacing(const TopoDS_Shape& face, const Frame& frame) {
    const BRepAdaptor_Surface surface(TopoDS::Face(face));
    return surface.GetType() == GeomAbs_Plane && std::abs(Dot(From(surface.Plane().Axis().Direction()), TowardViewer(frame))) > 1.0e-6;
}

/// The body as a section shows it that is turned flat.
TopoDS_Shape TurnedFlat(const Body& body, const Cut& cut, const std::vector<FlatStretch>& flat, const Frame& frame, int index, std::vector<Seam>& seams,
                      std::vector<CutFace>& cutFaces) {
    TopoDS_Compound pieces;
    BRep_Builder builder;
    builder.MakeCompound(pieces);
    bool any = false;
    for (std::size_t i = 0; i < flat.size(); ++i) {
        const TopoDS_Shape piece = PieceOf(body.shape, *cut.bent, flat[i]);
        if (piece.IsNull()) {
            continue;
        }
        any = true;
        builder.Add(pieces, piece);
        std::vector<std::pair<Vec2, Vec2>> outlines;
        if (!flat[i].isWhole) {
            for (auto& face : CutFaces(piece, {cut.at, cut.toward, {}}, frame, index)) {
                outlines.insert(outlines.end(), face.outline.begin(), face.outline.end());
                cutFaces.push_back(std::move(face));
            }
        }
        const auto add = [&](Seam& seam, Seam::Side& side) {
            side.cut.insert(side.cut.end(), outlines.begin(), outlines.end());
            AddToSeam(piece, *cut.bent, frame, seam.at, side.material);
        };
        if (i > 0) {
            add(seams[i - 1], seams[i - 1].after);
        }
        if (i < seams.size()) {
            add(seams[i], seams[i].before);
        }
    }
    return any ? TopoDS_Shape(pieces) : TopoDS_Shape();
}

/// Where a section cuts the model, for the lines of threads.
std::vector<Opening> OpeningsOf(const Cut* cut, const std::vector<FlatStretch>& flat, const Frame& frame) {
    std::vector<Opening> out(1);
    if (!cut) {
        return out;
    }
    out[0].level = Dot(cut->toward, cut->at);
    if (!cut->bent) {
        return out;
    }
    // From one end to the other along the section
    const auto between = [&](std::optional<double> level, bool isSlanted, double from, double to) {
        out.push_back({level, isSlanted, [bent = *cut->bent, frame, from, to](const Vec2& at) {
            const double along = AlongFlat(bent, Add(Mul(frame.right, at.u), Mul(frame.up, at.v)));
            return along >= from && along < to;
        }});
    };
    constexpr double kFar = std::numeric_limits<double>::max();
    if (cut->bent->unfolds) {
        for (const auto& stretch : flat) {
            if (stretch.isWhole) {
                between(std::nullopt, false, stretch.openStart ? -kFar : stretch.from, stretch.openEnd ? kFar : stretch.to);
            }
        }
        return out;
    }
    const auto& line = cut->bent->line;
    const auto along = [&](const Vec2& at) { return AlongFlat(*cut->bent, Add(Mul(cut->bent->parent.right, at.u), Mul(cut->bent->parent.up, at.v))); };
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const double ahead = Dot(cut->bent->viewer, Unit(Sub(line[i + 1], line[i])));
        const bool isFirst = i == 0;
        const bool isLast = i + 2 == line.size();
        if (std::abs(ahead) > 1.0 - 1.0e-9) {
            if (isFirst && ahead < 0.0) {
                between(std::nullopt, false, -kFar, along(line[1]));
            } else if (isLast && ahead > 0.0) {
                between(std::nullopt, false, along(line[i]), kFar);
            }
            continue;
        }
        const double level = Dot(cut->toward, Add(Mul(cut->bent->parent.right, line[i].u), Mul(cut->bent->parent.up, line[i].v)));
        between(level, std::abs(ahead) > 1.0e-9, isFirst ? -kFar : along(line[i]), isLast ? kFar : along(line[i + 1]));
    }
    return out;
}

} // namespace spark3d::drawing::detail
