#include "spark3d/simulation/flow_space.hpp"

#include "spark3d/kernel/occt_shape.hpp"
#include "vec.hpp"

#include <BOPAlgo_MakerVolume.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GeomLib_IsPlanarSurface.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeBuild_ReShape.hxx>
#include <ShapeUpgrade_ShapeDivideClosed.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::simulation {

namespace {

using Out = kernel::Result<FlowSpace>;
using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

// Room around a body, compared with its size across the wind.
constexpr double kUpwind = 5.0;
constexpr double kDownwind = 12.0;
constexpr double kBeside = 5.0;

ShapeMap FacesOf(const TopoDS_Shape& shape) {
    ShapeMap faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    return faces;
}

std::vector<TopoDS_Shape> SolidsOf(const TopoDS_Shape& shape) {
    std::vector<TopoDS_Shape> solids;
    for (TopExp_Explorer it(shape, TopAbs_SOLID); it.More(); it.Next()) {
        solids.push_back(it.Current());
    }
    return solids;
}

Bnd_Box BoxOf(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::AddOptimal(shape, box, false, false);
    return box;
}

/// A face that goes all the way round and ends in a tip, as on a nose cone, in three parts. Gmsh
/// cannot put triangles around such a tip: there is room for fewer than three, and they fold over
/// each other. With three parts, each one has a triangle of its own there.
TopoDS_Shape SplitAroundTips(const TopoDS_Shape& solid) {
    try {
        // Only the faces with a tip. Their neighbours get the same new corners on the rim they share.
        const opencascade::handle<ShapeBuild_ReShape> changes = new ShapeBuild_ReShape;
        const ShapeMap faces = FacesOf(solid);
        bool any = false;
        for (int i = 1; i <= faces.Extent(); ++i) {
            bool hasTip = false;
            for (TopExp_Explorer it(faces.FindKey(i), TopAbs_EDGE); it.More() && !hasTip; it.Next()) {
                hasTip = BRep_Tool::Degenerated(TopoDS::Edge(it.Current()));
            }
            if (hasTip) {
                ShapeUpgrade_ShapeDivideClosed divide(faces.FindKey(i));
                divide.SetNbSplitPoints(2);
                divide.SetContext(changes);
                any = divide.Perform(false) || any;
            }
        }
        if (!any) {
            return solid;
        }
        const TopoDS_Shape parts = changes->Apply(solid);
        if (!parts.IsNull() && parts.ShapeType() == TopAbs_SOLID && BRepCheck_Analyzer(parts).IsValid()) {
            return parts;
        }
    } catch (const Standard_Failure&) {
    }
    return solid;
}

Out AroundOrThrow(const TopoDS_Shape& body, const Vec3& wind) {
    // Work with the wind along X, and turn the result back.
    const gp_Pnt origin(0.0, 0.0, 0.0);
    const gp_Dir along(wind.x, wind.y, wind.z);
    const gp_Ax3 frame(origin, gp_Ax2(origin, along).XDirection(), along);
    gp_Trsf turn;
    turn.SetTransformation(frame);
    const TopoDS_Shape turned = BRepBuilderAPI_Transform(body, turn, true).Shape();
    double lo[3]{};
    double hi[3]{};
    BoxOf(turned).Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);

    FlowSpace space;
    space.around = true;
    space.length = hi[0] - lo[0];
    space.width = std::max(hi[1] - lo[1], hi[2] - lo[2]);
    // A long slender body still needs room for its boundary layer.
    const double reach = std::max(space.width, 0.2 * space.length);
    lo[0] -= kUpwind * reach;
    hi[0] += kDownwind * reach;
    for (int i = 1; i < 3; ++i) {
        lo[i] -= kBeside * reach;
        hi[i] += kBeside * reach;
    }
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(lo[0], lo[1], lo[2]), gp_Pnt(hi[0], hi[1], hi[2])).Shape();
    BRepAlgoAPI_Cut cut(box, turned);
    if (cut.HasErrors() || cut.Shape().IsNull()) {
        return Out::Failure("The space around the body could not be made");
    }
    // Closed hollows inside the body become solids of their own. The outer one is the largest.
    TopoDS_Shape outer;
    double largest = 0.0;
    for (const auto& solid : SolidsOf(cut.Shape())) {
        if (const double size = BoxOf(solid).SquareExtent(); size > largest) {
            largest = size;
            outer = solid;
        }
    }
    if (outer.IsNull()) {
        return Out::Failure("The space around the body could not be made");
    }
    outer = SplitAroundTips(outer);
    const ShapeMap faces = FacesOf(outer);
    const double near = 1.0e-4 * reach;
    for (int i = 1; i <= faces.Extent(); ++i) {
        double from[3]{};
        double to[3]{};
        BoxOf(faces.FindKey(i)).Get(from[0], from[1], from[2], to[0], to[1], to[2]);
        const auto on = [&](int axis, double at) { return std::abs(from[axis] - at) < near && std::abs(to[axis] - at) < near; };
        FlowSpace::Face face;
        if (on(0, lo[0])) {
            face.kind = FlowBoundary::Upwind;
        } else if (on(0, hi[0])) {
            face.kind = FlowBoundary::Downwind;
        } else if (on(1, lo[1]) || on(1, hi[1]) || on(2, lo[2]) || on(2, hi[2])) {
            face.kind = FlowBoundary::Side;
        }
        space.faces.push_back(face);
    }
    space.shape = kernel::FromOcctShape(BRepBuilderAPI_Transform(outer, turn.Inverted(), true).Shape());
    return Out::Success(std::move(space));
}

/// Finds the space inside a body that a flow fills
class InnerSpace {
public:
    InnerSpace(const TopoDS_Shape& body, const std::vector<FlowOpening>& openings) : body_(body), openings_(openings) {}

    Out Run();

private:
    struct Lid {
        TopoDS_Face face;
        int loadId = 0;
    };

    std::optional<Out> CloseOpenings();
    const Lid* LoadOf(const TopoDS_Shape& face);
    std::string ChooseSpace();

    const TopoDS_Shape& body_;
    const std::vector<FlowOpening>& openings_;
    ShapeMap faces_;
    std::vector<Lid> lids_;
    std::map<int, int> direct_; // Load by index of the face, for faces without holes
    FlowSpace space_;
    BOPAlgo_MakerVolume maker_;
    std::string open_;
    std::vector<std::pair<double, TopoDS_Shape>> found_; // With the volume
    std::size_t blind_ = 0;
};

Out InnerSpace::Run() {
    faces_ = FacesOf(body_);
    if (auto early = CloseOpenings()) {
        return std::move(*early);
    }

    // The lids share their edges with the body, so nothing has to be intersected, and the faces stay
    // the same ones.
    NCollection_List<TopoDS_Shape> parts;
    for (int i = 1; i <= faces_.Extent(); ++i) {
        parts.Append(faces_.FindKey(i));
    }
    for (const auto& lid : lids_) {
        parts.Append(lid.face);
    }
    maker_.SetArguments(parts);
    maker_.SetIntersect(false);
    maker_.SetAvoidInternalShapes(true);
    maker_.Perform();
    open_ = "The space inside the body is not closed. Give every hole that leads out of it a speed, a flow or a pressure";
    if (maker_.HasErrors()) {
        return Out::Failure(open_);
    }
    if (const std::string problem = ChooseSpace(); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Out::Success(std::move(space_));
}

std::optional<Out> InnerSpace::CloseOpenings() {
    for (const auto& opening : openings_) {
        for (const int index : opening.faceIndices) {
            if (index < 0 || index >= faces_.Extent()) {
                return Out::Failure("A face of an opening no longer exists");
            }
            const TopoDS_Face face = TopoDS::Face(faces_.FindKey(index + 1));
            const GeomLib_IsPlanarSurface plane(BRep_Tool::Surface(face), 1.0e-5);
            if (!plane.IsPlanar()) {
                return Out::Failure("An opening has to be in a flat face. Pick the flat face around the hole");
            }
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            bool hasHole = false;
            for (TopoDS_Iterator it(face); it.More(); it.Next()) {
                if (it.Value().ShapeType() != TopAbs_WIRE || it.Value().IsSame(outer)) {
                    continue;
                }
                hasHole = true;
                BRepBuilderAPI_MakeFace lid(plane.Plan(), TopoDS::Wire(it.Value()), true);
                if (lid.IsDone()) {
                    lids_.push_back({lid.Face(), opening.loadId});
                }
            }
            if (!hasHole) {
                direct_[index] = opening.loadId;
            }
        }
    }

    if (lids_.empty()) { // The body is the fluid itself.
        space_.shape = kernel::FromOcctShape(body_);
        space_.faces.resize(static_cast<std::size_t>(faces_.Extent()));
        for (const auto& [index, load] : direct_) {
            space_.faces[static_cast<std::size_t>(index)] = {FlowBoundary::Opening, load};
        }
        return Out::Success(std::move(space_));
    }
    if (!direct_.empty()) {
        return Out::Failure("One of the faces picked has no hole. Pick the flat face around each hole that the fluid passes");
    }
    return std::nullopt;
}

const InnerSpace::Lid* InnerSpace::LoadOf(const TopoDS_Shape& face) {
    const auto it = std::find_if(lids_.begin(), lids_.end(), [&](const Lid& lid) { return lid.face.IsSame(face); });
    return it == lids_.end() ? nullptr : &*it;
}

std::string InnerSpace::ChooseSpace() {
    for (const auto& solid : SolidsOf(maker_.Shape())) {
        std::set<int> loads;
        for (TopExp_Explorer it(solid, TopAbs_FACE); it.More(); it.Next()) {
            if (const Lid* lid = LoadOf(it.Current())) {
                loads.insert(lid->loadId);
            }
        }
        if (loads.size() == 1) {
            ++blind_; // Such as a threaded hole beside the opening
        } else if (loads.size() > 1) {
            GProp_GProps props;
            BRepGProp::VolumeProperties(solid, props);
            found_.emplace_back(std::abs(props.Mass()), solid);
        }
    }
    if (found_.empty()) {
        return blind_ > 0 ? "The openings are not connected with each other inside the body" : open_;
    }
    // Bolt holes can lead from one opening face to the other as well, but they are much smaller.
    std::sort(found_.begin(), found_.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    if (found_.size() > 1 && found_[1].first > 0.3 * found_[0].first) {
        return "The openings lead to separate spaces inside the body. Make a study for each of them";
    }
    const TopoDS_Shape& fluid = found_.front().second;
    const ShapeMap inside = FacesOf(fluid);
    for (int i = 1; i <= inside.Extent(); ++i) {
        const Lid* lid = LoadOf(inside.FindKey(i));
        space_.faces.push_back(lid ? FlowSpace::Face{FlowBoundary::Opening, lid->loadId} : FlowSpace::Face{});
    }
    space_.shape = kernel::FromOcctShape(fluid);
    return {};
}

Out InsideOrThrow(const TopoDS_Shape& body, const std::vector<FlowOpening>& openings) {
    return InnerSpace(body, openings).Run();
}

} // namespace

kernel::Result<FlowSpace> SpaceAround(const kernel::Shape& body, const Vec3& wind) {
    if (body.IsNull() || !(Length(wind) > 0.0)) {
        return Out::Failure("The wind needs a body and a direction");
    }
    try {
        return AroundOrThrow(kernel::OcctShape(body), Unit(wind));
    } catch (const Standard_Failure&) {
        return Out::Failure("The space around the body could not be made");
    }
}

kernel::Result<FlowSpace> SpaceInside(const kernel::Shape& body, const std::vector<FlowOpening>& openings) {
    if (body.IsNull() || openings.empty()) {
        return Out::Failure("Pick the faces around the openings");
    }
    try {
        return InsideOrThrow(kernel::OcctShape(body), openings);
    } catch (const Standard_Failure&) {
        return Out::Failure("The space inside the body could not be made");
    }
}

} // namespace spark3d::simulation
