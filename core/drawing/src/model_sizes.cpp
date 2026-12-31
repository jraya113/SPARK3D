#include "model_sizes.hpp"

#include "vec.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::drawing::detail {

/// Whether two states of a part have all their corners in the same places.
bool StandAlike(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> one;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> two;
    TopExp::MapShapes(a, TopAbs_VERTEX, one);
    TopExp::MapShapes(b, TopAbs_VERTEX, two);
    if (one.Extent() != two.Extent()) {
        return false;
    }
    for (int i = 1; i <= one.Extent(); ++i) {
        if (BRep_Tool::Pnt(TopoDS::Vertex(one.FindKey(i))).Distance(BRep_Tool::Pnt(TopoDS::Vertex(two.FindKey(i)))) > 1.0e-6) {
            return false;
        }
    }
    return true;
}

/// Adds the sizes that lie in the plane of the view.
void AddSizes(const std::vector<ModelDimension>& dimensions, const std::function<bool(const ModelDimension&)>& isShown, const Frame& frame, ViewGeometry& out) {
    constexpr double kLean = 1.0e-4; // Sine of an angle that counts as none
    const Vec3 toward = TowardViewer(frame);
    const auto reach = [](const Vec3& a) { return std::sqrt(Dot(a, a)); };
    for (const auto& each : dimensions) {
        const Vec3 normal = Unit(Cross(each.frame.right, each.frame.up));
        if ((each.flat && reach(Cross(normal, toward)) > kLean) || !isShown(each)) {
            continue;
        }
        ViewSize size;
        size.id = each.id;
        size.feature = each.feature;
        size.text = each.size.text;
        size.middle = Project(frame, each.middle);
        size.away = Sub(Project(frame, each.at), size.middle);
        const auto& places = each.size.places;
        if (IsRound(size.text.kind)) {
            if (places.size() != 1 || reach(Cross(Unit(places[0].direction), toward)) > kLean) {
                continue;
            }
            const Vec2 center = Project(frame, places[0].point);
            size.isCircle = true;
            size.radius = places[0].radius;
            size.places[0] = {center, center};
            size.sweep = places[0].sweep > 0.0 ? places[0].sweep : 2.0 * kPi;
            if (places[0].sweep > 0.0 && places[0].outline.size() == 1) {
                const Vec2 middle = Sub(Project(frame, places[0].outline[0]), center);
                size.start = std::atan2(middle.v, middle.u) - 0.5 * size.sweep;
                size.away = middle;
            }
            out.sizes.push_back(std::move(size));
            continue;
        }
        if (places.size() != 2) {
            continue;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            const bool isLine = places[i].kind == ModelPlace::Kind::Line && places[i].outline.size() == 2;
            size.places[i] = {Project(frame, isLine ? places[i].outline[0] : places[i].point), Project(frame, isLine ? places[i].outline[1] : places[i].point)};
        }
        if (size.text.kind != DimensionKind::Angle) {
            // Level on the model can be upright in the view.
            const Vec3 span = Add(places[1].point, Mul(places[0].point, -1.0));
            const Vec3 along = size.text.kind == DimensionKind::Horizontal ? each.frame.right : size.text.kind == DimensionKind::Vertical ? each.frame.up
                                                                                                                                       : span;
            const bool isAligned = size.text.kind == DimensionKind::Aligned;
            if (reach(along) < kSame || std::abs(Dot(Unit(along), toward)) > kLean) {
                continue;
            }
            const Vec2 way = Unit(Project(frame, along));
            if (std::abs(way.v) < kLean) {
                size.text.kind = DimensionKind::Horizontal;
            } else if (std::abs(way.u) < kLean) {
                size.text.kind = DimensionKind::Vertical;
            } else if (!isAligned) {
                continue;
            }
            if (Length(size.away) < kSame) {
                size.away = Left(way);
            }
        }
        out.sizes.push_back(std::move(size));
    }
}

Bnd_Box BoxAround(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    if (!box.IsVoid()) {
        box.Enlarge(kTouch);
    }
    return box;
}

double DistanceBetween(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    const BRepExtrema_DistShapeShape found(a, b);
    return found.IsDone() ? found.Value() : std::numeric_limits<double>::max();
}

/// The places on the model that a size holds on to.
std::vector<Vec3> PointsOf(const ModelSize& size) {
    std::vector<Vec3> out;
    for (const auto& place : size.places) {
        if (place.outline.empty()) {
            out.push_back(place.point);
        }
        out.insert(out.end(), place.outline.begin(), place.outline.end());
    }
    return out;
}

/// The bodies that all of these points are on, or closest to. More than one where they touch. None when
/// no body reaches all of the points.
Choice OwnersOf(const std::vector<Vec3>& points, const std::vector<Body>& bodies, const std::vector<Bnd_Box>& boxes) {
    std::vector<std::size_t> near;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto isInside = [&](const Vec3& p) { return !boxes[i].IsOut(gp_Pnt(p.x, p.y, p.z)); };
        if (bodies[i].id != kWeldBody && !boxes[i].IsVoid() && std::all_of(points.begin(), points.end(), isInside)) {
            near.push_back(i);
        }
    }
    Choice out;
    if (near.size() == 1) {
        out.insert(bodies[near.front()].id);
        return out;
    }
    std::vector<double> away;
    for (const auto i : near) {
        double most = 0.0;
        for (const auto& p : points) {
            most = std::max(most, DistanceBetween(BRepBuilderAPI_MakeVertex(gp_Pnt(p.x, p.y, p.z)).Shape(), bodies[i].shape));
        }
        away.push_back(most);
    }
    for (std::size_t k = 0; k < near.size(); ++k) {
        if (away[k] < *std::min_element(away.begin(), away.end()) + kTouch) {
            out.insert(bodies[near[k]].id);
        }
    }
    return out;
}

bool HaveCommon(const Choice& a, const Choice& b) {
    return std::any_of(a.begin(), a.end(), [&](const std::string& each) { return b.contains(each); });
}

} // namespace spark3d::drawing::detail
