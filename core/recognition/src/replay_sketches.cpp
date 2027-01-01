#include "design_replay.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The sketches of a replayed part, and the planes and axes of its steps.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;
namespace param = document::param;

bool Replay::IsNote(const Json& operation) const {
    if (Kind(operation) == "sheet_metal") {
        static const std::set<std::string, std::less<>> kNotes{"sldprt:sheet_metal", "sldprt:bend", "sldprt:sketched_bend",
                                                               "sldprt:flatten_bend"};
        const Json& what = At(operation, {"value", "kind"});
        return Kind(what) == "flat_pattern" || kNotes.contains(Text(At(what, "value")));
    }
    return Kind(operation) == "thread" && !design_.IsTrue(At(operation, {"value", "spec", "modeled"}));
}

std::string Replay::SketchOf(const std::vector<cadir::Pick>& picks) {
    std::string found;
    for (const auto& pick : picks) {
        const std::string id = pick.kind == "sketch" ? Text(*pick.target) : Text(At(*pick.target, "sketch"));
        if ((pick.kind != "sketch" && pick.kind != "sketch_region") || id.empty()) {
            throw Problem{"its outline is not a sketch"};
        }
        if (!found.empty() && found != id) {
            throw Problem{"its outline is in several sketches"};
        }
        found = id;
    }
    if (found.empty()) {
        throw Problem{"the file does not say which sketch it uses"};
    }
    return found;
}

PlacedSketch Replay::Sketch(const std::string& id) {
    if (const auto it = sketches_.find(id); it != sketches_.end()) {
        return it->second;
    }
    const auto drawn = design_.SketchOf(id);
    if (!drawn || !drawn->whole || drawn->curves.empty()) {
        throw Problem{"its sketch could not be read"};
    }
    PlacedSketch out;
    out.normal = drawn->normal;
    const auto outline = std::find_if(drawn->curves.begin(), drawn->curves.end(), [](const auto& c) { return !c.construction; });
    const gp_Pnt at = outline == drawn->curves.end() ? drawn->origin : PointOn(outline->edge, 0.5);
    FeatureNode node = SketchAt(at, drawn->normal, out.plane);
    ProfileSketch drawing(out.plane);
    for (const bool round : {true, false}) { // Arcs first, because they decide where their ends are.
        for (const auto& curve : drawn->curves) {
            if ((BRepAdaptor_Curve(curve.edge).GetType() == GeomAbs_Circle) == round) {
                out.curves[curve.id] = drawing.Draw(curve.edge, curve.construction);
            }
        }
    }
    return Keep(id, std::move(node), drawing, std::move(out));
}

PlacedSketch Replay::Marks(const std::string& id, const std::vector<gp_Pnt>& points, const gp_Dir& normal) {
    PlacedSketch out;
    out.normal = normal;
    FeatureNode node = SketchAt(points.front(), normal, out.plane);
    ProfileSketch drawing(out.plane);
    for (const auto& p : points) {
        drawing.AddMark(p);
    }
    return Keep(id, std::move(node), drawing, std::move(out));
}

std::vector<document::AreaRef> Replay::AreasOf(const std::vector<cadir::Pick>& picks, const PlacedSketch& sketch) const {
    std::vector<document::AreaRef> out;
    if (std::any_of(picks.begin(), picks.end(), [](const auto& pick) { return pick.kind == "sketch"; })) {
        return out;
    }
    const auto feature = Session().GetFeature(sketch.feature);
    const auto areas = document::AreasOf(*feature->sketch, sketch.plane);
    if (!areas) {
        throw Problem{"its outline is not closed"};
    }
    for (const auto& pick : picks) {
        const Json& region = At(*pick.target, "region");
        // Only the curves around the region, which may cross others that are in the sketch.
        document::SketchData around = *feature->sketch;
        std::vector<int> wanted;
        const auto use = [&](const Json& loop) {
            for (const auto& piece : loop.is_array() ? loop : Json::array()) {
                const auto curve = sketch.curves.find(Text(At(piece, "entity")));
                if (curve == sketch.curves.end()) {
                    throw Problem{"its outline could not be read"};
                }
                wanted.push_back(curve->second);
            }
        };
        use(At(region, "outer"));
        for (const auto& hole : At(region, "holes").is_array() ? At(region, "holes") : Json::array()) {
            use(hole);
        }
        for (auto& curve : around.curves) {
            curve.construction = std::find(wanted.begin(), wanted.end(), curve.id) == wanted.end();
        }
        around.constraints.clear();
        const auto faces = document::ProfileFaces(around, sketch.plane, {});
        if (!faces) {
            throw Problem{"its outline is not closed"};
        }
        const TopoDS_Shape& whole = kernel::OcctShape(faces.value);
        const std::size_t before = out.size();
        for (const auto& area : areas.value) {
            const auto& in = area.ref.inside;
            const auto& p = sketch.plane;
            const gp_Dir x = DirectionOf(p.xDir);
            const gp_Dir y = DirectionOf(p.normal).Crossed(x);
            const gp_Pnt at = PointOf(p.origin).Translated(gp_Vec(x) * in.u + gp_Vec(y) * in.v);
            if (DistanceToSurface(at, whole) < 1.0e-6) {
                out.push_back(area.ref);
            }
        }
        if (out.size() == before) {
            throw Problem{"its outline could not be found again"};
        }
    }
    return out;
}

std::vector<gp_Pnt> Replay::WithoutLoosePoints(const std::vector<gp_Pnt>& places, const gp_Dir& into, double diameter) const {
    std::vector<gp_Pnt> out;
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (const auto& place : places) {
        for (int i = 1; i <= faces.Extent(); ++i) {
            const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
            if (surface.GetType() == GeomAbs_Cylinder && AreParallel(surface.Cylinder().Axis().Direction(), into) &&
                surface.Cylinder().Radius() > 0.4 * diameter && gp_Lin(surface.Cylinder().Axis()).Distance(place) < kSamePlace) {
                out.push_back(place);
                break;
            }
        }
    }
    return out;
}

void Replay::SetPlane(FeatureNode& f, const cadir::PlaneAt& plane) {
    const std::pair<document::StandardPlane, gp_Dir> mains[] = {{document::StandardPlane::XY, gp_Dir(0, 0, 1)},
                                                                {document::StandardPlane::XZ, gp_Dir(0, 1, 0)},
                                                                {document::StandardPlane::YZ, gp_Dir(1, 0, 0)}};
    for (const auto& [main, normal] : mains) {
        if (!AreParallel(normal, plane.normal)) {
            continue;
        }
        const double offset = Along(normal, plane.origin);
        if (std::abs(offset) < 1.0e-6) {
            f.parameters[param::kPlane] = AsNumber(main);
            return;
        }
        FeatureNode work = NewFeature(FeatureType::WorkPlane, "Work Plane");
        work.outputBodyId.clear();
        work.targetBodyId.clear();
        work.parameters = {{param::kPlane, AsNumber(main)}, {param::kOffset, Clean(offset)}};
        if (Add({work}, std::nullopt)) {
            f.referenceFeatureId = work.id;
            return;
        }
    }
    for (const auto& face : Session().ListFaces(bodyId_)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && AreParallel(DirectionOf(face.info.normal), plane.normal) &&
            std::abs(Along(plane.normal, PointOf(face.info.centroid)) - Along(plane.normal, plane.origin)) < kSamePlace) {
            f.toolBodyId = bodyId_;
            f.toolFaceId = face.id;
            return;
        }
    }
    throw Problem{"its plane follows no face of the part"};
}

double Replay::SetAxis(FeatureNode& f, const gp_Ax1& axis) const {
    const gp_Lin line(axis);
    const std::array mains{gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)};
    for (std::size_t i = 0; i < mains.size(); ++i) {
        if (AreParallel(mains[i], axis.Direction()) && line.Distance(gp_Pnt()) < 1.0e-6) {
            f.parameters[param::kAxis] = static_cast<double>(i);
            return mains[i].Dot(axis.Direction()) > 0.0 ? 1.0 : -1.0;
        }
    }
    const ShapeMap faces = SubShapes(Body(), TopAbs_FACE);
    for (const auto& face : Session().ListFaces(bodyId_)) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(face.currentIndex + 1)));
        if (surface.GetType() == GeomAbs_Cylinder && AreParallel(surface.Cylinder().Axis().Direction(), axis.Direction()) &&
            line.Distance(surface.Cylinder().Location()) < 1.0e-5) {
            f.toolBodyId = bodyId_;
            f.toolFaceId = face.id;
            return surface.Cylinder().Axis().Direction().Dot(axis.Direction()) > 0.0 ? 1.0 : -1.0;
        }
    }
    throw Problem{"copies around this axis are not supported yet"};
}

} // namespace spark3d::recognition::replay
