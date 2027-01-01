#include "spark3d/kernel/mold_split.hpp"

#include "mold_dividing.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <gp.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>

#include <cctype>
#include <cmath>
#include <cstddef>
#include <exception>
#include <utility>
#include <vector>

namespace spark3d::kernel::mold {

namespace {

const char* const kBadHalves = "The mold halves came out damaged. Try another pull direction or other margins";

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props, 1.0e-7); // The plain call is too coarse for twisted faces
    return props.Mass();
}

/// True when the halves, each moved its own way out by `step`, run into the part.
bool HitPart(const TopoDS_Shape& cavity, const TopoDS_Shape& core, const TopoDS_Solid& part, double step,
             double allowed, Budget& budget) {
    gp_Trsf up;
    up.SetTranslation(gp_Vec(0.0, 0.0, step));
    gp_Trsf down;
    down.SetTranslation(gp_Vec(0.0, 0.0, -step));
    // Both in one operation: they move apart, so they cannot get in each other's way.
    ShapeList objects;
    ShapeList tools;
    objects.Append(cavity.Moved(TopLoc_Location(up)));
    objects.Append(core.Moved(TopLoc_Location(down)));
    tools.Append(part);
    BRepAlgoAPI_Common common;
    if (!Run(common, objects, tools, budget)) {
        Fail("The mold halves could not be checked for opening. Try another pull direction or other margins");
    }
    return VolumeOf(common.Shape()) > allowed;
}

TopoDS_Solid PartInMoldFrame(const Shape& part, const gp_Trsf& toMold) {
    const TopoDS_Shape& given = UnwrapShape(part);
    if (given.IsNull()) {
        Fail("There is no part to make a mold for");
    }
    const auto solids = SolidsOf(given);
    if (solids.size() != 1) {
        Fail("A mold needs exactly one solid part");
    }
    // A true copy: nothing that happens here may change the part of the caller.
    BRepBuilderAPI_Transform place(solids.front(), toMold, true);
    if (!place.IsDone() || place.Shape().IsNull() || place.Shape().ShapeType() != TopAbs_SOLID) {
        Fail("The part could not be prepared for the mold");
    }
    TopoDS_Solid solid = TopoDS::Solid(place.Shape());
    if (!BRepCheck_Analyzer(solid).IsValid()) {
        Fail("The part is not a sound solid. Repair it before making a mold");
    }
    if (VolumeOf(solid) < 0.0) {
        solid.Reverse(); // Inside out: the normals must point out of the material
    }
    if (!(VolumeOf(solid) > 0.0)) {
        Fail("The part has no volume");
    }
    if (SubShapes(solid, TopAbs_SHELL).Extent() != 1) {
        Fail("The part has a closed hollow space inside that no mold half can reach. Open it or fill it first");
    }
    return solid;
}

/// Makes the halves once it is known where the faces of the part are divided.
MoldHalves MakeHalves(const TopoDS_Solid& part, const std::vector<TopoDS_Edge>& silhouettes,
                      const std::vector<WallCut>& cuts, const MoldSpec& spec, const gp_Trsf& toWorld, Budget& budget) {
    TopoDS_Solid solid = part;
    const double partVolume = VolumeOf(solid);
    if (!silhouettes.empty() || !cuts.empty()) {
        std::vector<TopoDS_Edge> edges = silhouettes;
        for (const WallCut& cut : cuts) {
            BRepBuilderAPI_MakeEdge edge(cut.from, cut.to);
            if (!edge.IsDone()) {
                Fail(kNoOutline);
            }
            edges.push_back(edge.Edge());
        }
        solid = DivideFaces(solid, edges, budget);
    }

    Bnd_Box bounds;
    BRepBndLib::AddOptimal(solid, bounds, false, false);
    const gp_Pnt low = bounds.CornerMin();
    const gp_Pnt high = bounds.CornerMax();
    const double partSize = low.Distance(high);
    const Block block{low.X() - spec.sideMargin, high.X() + spec.sideMargin, low.Y() - spec.sideMargin,
                      high.Y() + spec.sideMargin, low.Z() - spec.coreMargin, high.Z() + spec.cavityMargin};

    const PartFaces faces = AssignHalves(solid, spec.wallsToCore, partSize, cuts);
    budget.Check();
    const std::vector<Loop> loops = PartingLoops(solid, faces, partSize);
    const bool flat = loops.front().zHigh - loops.front().zLow < 1.0e-5 * partSize;

    ShapeList knives;
    const TopoDS_Face level = flat ? FlatSurround(loops.front(), block) : TopoDS_Face();
    if (!level.IsNull()) {
        knives.Append(level);
    } else {
        for (const TopoDS_Shape& face : FanSurround(loops.front(), block)) {
            knives.Append(face);
        }
    }
    for (std::size_t i = 1; i < loops.size(); ++i) {
        knives.Append(ShutOff(loops[i]));
    }
    budget.Check();

    // The steel: the block with the part as a hollow. No boolean needed, the part lies well inside.
    BRepPrimAPI_MakeBox box(gp_Pnt(block.xLow, block.yLow, block.zLow), gp_Pnt(block.xHigh, block.yHigh, block.zHigh));
    const TopoDS_Shell skin = box.Shell();
    const TopoDS_Face top = box.TopFace();
    const TopoDS_Face bottom = box.BottomFace();
    TopoDS_Solid steel;
    BRep_Builder builder;
    builder.MakeSolid(steel);
    builder.Add(steel, skin);
    builder.Add(steel, SubShapes(solid, TopAbs_SHELL).FindKey(1).Reversed());
    const double blockVolume = (block.xHigh - block.xLow) * (block.yHigh - block.yLow) * (block.zHigh - block.zLow);

    ShapeList objects;
    objects.Append(steel);
    BRepAlgoAPI_Splitter splitter;
    if (!Run(splitter, objects, knives, budget)) {
        Fail(kNoHalves);
    }

    // Every piece belongs to the half whose faces of the part it carries.
    enum Mark { kCavityFace = 1, kCoreFace = 2, kTop = 4, kBottom = 8 };
    NCollection_IndexedDataMap<TopoDS_Shape, int, TopTools_ShapeMapHasher> marks;
    const auto mark = [&](const TopoDS_Shape& face, int value) {
        const ShapeList& images = splitter.Modified(face);
        if (images.IsEmpty()) {
            marks.Add(face, value);
        }
        for (const TopoDS_Shape& image : images) {
            marks.Add(image, value);
        }
    };
    for (int i = 1; i <= faces.faces.Extent(); ++i) {
        const bool inCavity = faces.half[static_cast<std::size_t>(i - 1)] == Half::Cavity;
        mark(faces.faces.FindKey(i), inCavity ? kCavityFace : kCoreFace);
    }
    mark(top, kTop);
    mark(bottom, kBottom);
    std::vector<TopoDS_Shape> cavityPieces;
    std::vector<TopoDS_Shape> corePieces;
    for (const TopoDS_Shape& piece : SolidsOf(splitter.Shape())) {
        int found = 0;
        for (TopExp_Explorer it(piece, TopAbs_FACE); it.More(); it.Next()) {
            if (const int* value = marks.Seek(it.Current())) {
                found |= *value;
            }
        }
        const bool cavity = (found & kCavityFace) != 0 || ((found & kCoreFace) == 0 && (found & kTop) != 0);
        const bool core = (found & kCoreFace) != 0 || ((found & kCavityFace) == 0 && (found & kBottom) != 0);
        if (cavity == core) {
            Fail(kNoHalves); // The parting surface leaks, or a piece hangs between its sheets
        }
        (cavity ? cavityPieces : corePieces).push_back(piece);
    }
    const TopoDS_Shape cavity = Join(cavityPieces, budget);
    const TopoDS_Shape core = Join(corePieces, budget);

    if (!BRepCheck_Analyzer(cavity).IsValid() || !BRepCheck_Analyzer(core).IsValid()) {
        Fail(kBadHalves);
    }
    const double cavityVolume = VolumeOf(cavity);
    const double coreVolume = VolumeOf(core);
    if (!(cavityVolume > 0.0) || !(coreVolume > 0.0) ||
        std::abs(blockVolume - partVolume - cavityVolume - coreVolume) > 1.0e-6 * blockVolume) {
        Fail(kBadHalves);
    }

    // The proof that the mold opens: neither half may run into the part on its way out.
    const double height = high.Z() - low.Z();
    for (const double step : {0.02 * height, 0.5 * height}) {
        if (HitPart(cavity, core, solid, step, 1.0e-6 * partVolume, budget)) {
            Fail(kUndercut);
        }
    }

    MoldHalves halves;
    halves.cavity = WrapShape(BRepBuilderAPI_Transform(cavity, toWorld, true).Shape());
    halves.core = WrapShape(BRepBuilderAPI_Transform(core, toWorld, true).Shape());
    halves.flat = flat;
    for (const Loop& loop : loops) {
        std::vector<Vec3> line;
        for (const gp_Pnt& point : loop.points) {
            const gp_Pnt world = point.Transformed(toWorld);
            line.push_back({world.X(), world.Y(), world.Z()});
        }
        halves.partingLines.push_back(std::move(line));
    }
    return halves;
}

MoldHalves Solve(const Shape& part, const MoldSpec& spec) {
    const double pullLength = std::hypot(spec.pull.x, spec.pull.y, spec.pull.z);
    if (!std::isfinite(pullLength) || !(pullLength > 1.0e-12)) {
        Fail("The pull direction has no length");
    }
    if (!(spec.sideMargin > 0.0) || !(spec.cavityMargin > 0.0) || !(spec.coreMargin > 0.0) ||
        !std::isfinite(spec.sideMargin + spec.cavityMargin + spec.coreMargin)) {
        Fail("The margins of the mold block must be larger than zero");
    }
    if (!(spec.shrinkage >= -50.0) || !(spec.shrinkage <= 100.0)) {
        Fail("The shrinkage must be between -50 and 100 percent");
    }
    Budget budget;

    // The mold frame keeps the world axes when the pull is the world z, so the block stays square to them.
    const gp_Dir pull(spec.pull.x, spec.pull.y, spec.pull.z);
    const bool upright = std::hypot(pull.X(), pull.Y()) < 1.0e-9;
    const gp_Ax3 frame(gp::Origin(), pull, upright ? gp::DX() : gp_Dir(-pull.Y(), pull.X(), 0.0));
    gp_Trsf turn;
    turn.SetTransformation(frame);
    gp_Trsf scale;
    scale.SetScale(gp::Origin(), 1.0 + spec.shrinkage / 100.0);
    const gp_Trsf toMold = turn * scale;
    const gp_Trsf toWorld = turn.Inverted();

    const TopoDS_Solid solid = PartInMoldFrame(part, toMold);

    // The edges along which faces that look both up and down must be divided.
    std::vector<TopoDS_Edge> silhouettes;
    std::vector<Tilt> tilts;
    const ShapeMap given = SubShapes(solid, TopAbs_FACE);
    for (int i = 1; i <= given.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(given.FindKey(i));
        tilts.emplace_back(SampleFace(face));
        if (tilts.back().Up() && tilts.back().Down()) {
            const auto edges = SilhouetteEdges(face);
            silhouettes.insert(silhouettes.end(), edges.begin(), edges.end());
        }
        budget.Check();
    }

    Bnd_Box bounds;
    BRepBndLib::AddOptimal(solid, bounds, false, false);
    const double size = bounds.CornerMin().Distance(bounds.CornerMax());
    const std::vector<WallCut> cuts = WallCuts(solid, given, tilts, silhouettes, size);
    if (!cuts.empty()) {
        // Cutting walls is an extra. When it does not lead to a sound mold, go on as without it.
        try {
            return MakeHalves(solid, silhouettes, cuts, spec, toWorld, budget);
        } catch (const Stop&) {
            budget.Check();
        } catch (const Standard_Failure&) {
            budget.Check();
        }
    }
    return MakeHalves(solid, silhouettes, {}, spec, toWorld, budget);
}

} // namespace

std::vector<TopoDS_Shape> SolidsOf(const TopoDS_Shape& shape) {
    std::vector<TopoDS_Shape> solids;
    const ShapeMap map = SubShapes(shape, TopAbs_SOLID);
    for (int i = 1; i <= map.Extent(); ++i) {
        solids.push_back(map.FindKey(i));
    }
    return solids;
}

} // namespace spark3d::kernel::mold

namespace spark3d::kernel {

using namespace mold;

Result<MoldHalves> SplitMold(const Shape& part, const MoldSpec& spec) {
    try {
        return Result<MoldHalves>::Success(Solve(part, spec));
    } catch (const Stop& stop) {
        return Result<MoldHalves>::Failure(stop.reason);
    } catch (const Standard_Failure&) {
        return Result<MoldHalves>::Failure(kBadHalves);
    } catch (const std::exception&) {
        return Result<MoldHalves>::Failure(kBadHalves);
    } catch (...) {
        return Result<MoldHalves>::Failure(kBadHalves);
    }
}

} // namespace spark3d::kernel
