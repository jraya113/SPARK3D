#include "prism_walls.hpp"

#include "flat_regions.hpp"
#include "kernel_helpers.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Bnd_Box.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::kernel::detail {

namespace {

constexpr double kParallel = 1.0e-7;
constexpr double kSameHeight = 1.0e-5;

gp_Dir OutwardsFrom(const TopoDS_Face& face, const BRepAdaptor_Surface& surface) {
    const gp_Pln plane = surface.Plane();
    const gp_Dir normal = plane.XAxis().Direction().Crossed(plane.YAxis().Direction());
    return face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal;
}

/// How many faces lie square to `way`. Nothing when another face does not run along it.
std::optional<int> EndsAlong(const ShapeMap& faces, const gp_Dir& way) {
    int ends = 0;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)));
        const bool isFlat = surface.GetType() == GeomAbs_Plane;
        const gp_Dir axis = isFlat ? surface.Plane().Axis().Direction() : surface.Cylinder().Axis().Direction();
        const bool isParallel = axis.IsParallel(way, kParallel);
        if (!isParallel && !(isFlat && axis.IsNormal(way, kParallel))) {
            return std::nullopt;
        }
        ends += isFlat && isParallel ? 1 : 0;
    }
    return ends;
}

/// The direction in which the outline changes least often.
std::optional<gp_Dir> DirectionOf(const ShapeMap& faces) {
    std::vector<gp_Dir> ways;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)));
        if (surface.GetType() != GeomAbs_Plane && surface.GetType() != GeomAbs_Cylinder) {
            return std::nullopt;
        }
        const gp_Dir way = surface.GetType() == GeomAbs_Plane ? surface.Plane().Axis().Direction() : surface.Cylinder().Axis().Direction();
        if (std::none_of(ways.begin(), ways.end(), [&](const gp_Dir& other) { return other.IsParallel(way, kParallel); })) {
            ways.push_back(way);
        }
    }
    std::optional<gp_Dir> best;
    int least = faces.Extent() + 1;
    for (const gp_Dir& way : ways) {
        const auto ends = EndsAlong(faces, way);
        if (ends && *ends > 0 && *ends < least) {
            least = *ends;
            best = way;
        }
    }
    return best;
}

/// A height at which the outline changes. Nothing is known about a side without faces.
struct Level {
    double height = 0.0;
    std::optional<bool> isOpenAbove; // The faces that look up
    std::optional<bool> isOpenBelow;
};

/// Nothing when only some of the faces that lie in one plane and look the same way are open.
std::optional<std::vector<Level>> LevelsOf(const ShapeMap& faces, const ShapeMap& open) {
    std::vector<Level> out;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane || std::abs(surface.Plane().Axis().Direction().Z()) < 0.5) {
            continue;
        }
        const double height = surface.Plane().Location().Z();
        auto level = std::find_if(out.begin(), out.end(), [&](const Level& l) { return std::abs(l.height - height) < kSameHeight; });
        if (level == out.end()) {
            level = out.insert(out.end(), {height, {}, {}});
        }
        auto& side = OutwardsFrom(face, surface).Z() > 0.0 ? level->isOpenAbove : level->isOpenBelow;
        const bool isOpen = open.Contains(face);
        if (side && *side != isOpen) {
            return std::nullopt;
        }
        side = isOpen;
    }
    std::sort(out.begin(), out.end(), [](const Level& a, const Level& b) { return a.height < b.height; });
    return out;
}

/// The outlines of the body halfway between two heights, with the sides that are open marked.
std::optional<Outlines> SliceOf(const TopoDS_Shape& body, const std::vector<TopoDS_Face>& openSides, double height) {
    Bnd_Box box;
    BRepBndLib::Add(body, box);
    const gp_Pnt low = box.CornerMin();
    const gp_Pnt high = box.CornerMax();
    const TopoDS_Shape sheet =
        BRepBuilderAPI_MakeFace(gp_Pln(gp_Pnt(0.0, 0.0, height), gp_Dir(0.0, 0.0, 1.0)), low.X() - 1.0, high.X() + 1.0, low.Y() - 1.0, high.Y() + 1.0);
    const TopoDS_Shape slice = RunBoolean<BRepAlgoAPI_Common>(sheet, body);
    if (slice.IsNull()) {
        return std::nullopt;
    }
    Outlines out;
    for (TopExp_Explorer face(slice, TopAbs_FACE); face.More(); face.Next()) {
        const auto some = OutlinesOf(TopoDS::Face(face.Current()));
        if (!some) {
            return std::nullopt;
        }
        out.insert(out.end(), some->begin(), some->end());
    }
    for (FlatCurve& curve : out) {
        const gp_XY at = curve.At(0.5);
        const TopoDS_Shape point = BRepBuilderAPI_MakeVertex(gp_Pnt(at.X(), at.Y(), height)).Vertex();
        curve.isOpen = std::any_of(openSides.begin(), openSides.end(), [&](const TopoDS_Face& side) {
            const BRepExtrema_DistShapeShape between(point, side);
            return between.IsDone() && between.Value() < kSameHeight;
        });
    }
    return out;
}

/// The body as layers, each with one outline.
struct Stack {
    std::vector<Level> levels;
    std::vector<Outlines> slices; // One between each two levels
};

/// The outlines that say what may be taken away at a height. Nothing when the whole layer is wall.
std::optional<std::vector<std::size_t>> SlicesAround(const Stack& stack, double height, double thickness) {
    std::size_t own = 0;
    while (own + 1 < stack.slices.size() && stack.levels[own + 1].height < height) {
        ++own;
    }
    std::vector<std::size_t> out{own};
    for (std::size_t i = own + 1; stack.levels[i].height - height < thickness && !stack.levels[i].isOpenAbove.value_or(false); ++i) {
        if (i == stack.slices.size()) {
            return std::nullopt;
        }
        out.push_back(i);
    }
    for (std::size_t i = own; height - stack.levels[i].height < thickness && !stack.levels[i].isOpenBelow.value_or(false); --i) {
        if (i == 0) {
            return std::nullopt;
        }
        out.push_back(i - 1);
    }
    std::sort(out.begin(), out.end());
    return out;
}

/// The space inside the walls, as straight pieces on top of each other.
ShapeList InsideOf(const Stack& stack, double thickness, TimeLimit& limit) {
    std::vector<double> heights;
    for (const Level& level : stack.levels) {
        for (const double height : {level.height - thickness, level.height, level.height + thickness}) {
            if (height > stack.levels.front().height - kSameHeight && height < stack.levels.back().height + kSameHeight) {
                heights.push_back(height);
            }
        }
    }
    std::sort(heights.begin(), heights.end());
    heights.erase(std::unique(heights.begin(), heights.end(), [](double a, double b) { return b - a < kSameHeight; }), heights.end());
    ShapeList out;
    for (std::size_t i = 0; i + 1 < heights.size() && !limit.IsOver();) {
        const auto around = SlicesAround(stack, 0.5 * (heights[i] + heights[i + 1]), thickness);
        std::size_t top = i + 1;
        while (top + 1 < heights.size() && SlicesAround(stack, 0.5 * (heights[top] + heights[top + 1]), thickness) == around) {
            ++top;
        }
        if (around) {
            std::vector<const Outlines*> areas;
            for (const std::size_t slice : *around) {
                areas.push_back(&stack.slices[slice]);
            }
            for (const TopoDS_Face& face : DeepInside(areas, thickness)) {
                gp_Trsf up;
                up.SetTranslation(gp_Vec(0.0, 0.0, heights[i]));
                out.Append(BRepPrimAPI_MakePrism(face.Moved(TopLoc_Location(up)), gp_Vec(0.0, 0.0, heights[top] - heights[i])).Shape());
            }
        }
        i = top;
    }
    return out;
}

std::optional<Stack> StackOf(const TopoDS_Shape& body, const ShapeMap& open) {
    const auto levels = LevelsOf(SubShapes(body, TopAbs_FACE), open);
    if (!levels || levels->size() < 2) {
        return std::nullopt;
    }
    std::vector<TopoDS_Face> openSides;
    for (int i = 1; i <= open.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(open(i)));
        if (surface.GetType() != GeomAbs_Plane || std::abs(surface.Plane().Axis().Direction().Z()) < 0.5) {
            openSides.push_back(TopoDS::Face(open(i)));
        }
    }
    Stack out{*levels, {}};
    for (std::size_t i = 0; i + 1 < levels->size(); ++i) {
        auto slice = SliceOf(body, openSides, 0.5 * ((*levels)[i].height + (*levels)[i + 1].height));
        if (!slice || slice->empty()) {
            return std::nullopt;
        }
        out.slices.push_back(std::move(*slice));
    }
    return out;
}

TopoDS_Shape CutOut(const TopoDS_Shape& body, const ShapeList& pieces, TopologyTracker& tracker, TimeLimit& limit) {
    ShapeList bodies;
    bodies.Append(WorkingCopy(body, &tracker));
    BRepAlgoAPI_Cut cut;
    cut.SetArguments(bodies);
    cut.SetTools(pieces);
    cut.Build(limit.Range());
    if (!cut.IsDone() || limit.IsOver()) {
        return {};
    }
    for (const TopoDS_Shape& piece : pieces) {
        bodies.Append(piece);
    }
    tracker.Apply(bodies, cut);
    return UnifyFaces(cut.Shape(), tracker);
}

} // namespace

TopoDS_Shape PrismWalls(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyTracker& tracker, TimeLimit& limit) {
    try {
        const auto way = DirectionOf(SubShapes(body, TopAbs_FACE));
        if (!way) {
            return {};
        }
        gp_Trsf upright;
        upright.SetTransformation(gp_Ax3(gp_Pnt(0.0, 0.0, 0.0), *way));
        const TopLoc_Location turned(upright);
        ShapeMap turnedOpen;
        for (int i = 1; i <= open.Extent(); ++i) {
            turnedOpen.Add(open(i).Moved(turned));
        }
        TopoDS_Shape walls;
        GuardLibrary([&] {
            const auto stack = StackOf(body.Moved(turned), turnedOpen);
            const ShapeList inside = stack ? InsideOf(*stack, thickness, limit) : ShapeList();
            if (inside.IsEmpty()) {
                return;
            }
            ShapeList pieces;
            for (const TopoDS_Shape& piece : inside) {
                pieces.Append(piece.Moved(turned.Inverted()));
            }
            walls = CutOut(body, pieces, tracker, limit);
        });
        return !walls.IsNull() && CountSolids(walls) == 1 ? TopExp_Explorer(walls, TopAbs_SOLID).Current() : walls;
    } catch (const Standard_Failure&) {
        return {};
    }
}

} // namespace spark3d::kernel::detail
