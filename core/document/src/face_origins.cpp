#include "face_origins.hpp"

#include "feature_support.hpp"
#include "kept_names.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/faces_behind.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::document {

using namespace support;

namespace {

using kernel::SurfacePlace;
using kernel::Vec2;

using Names = std::vector<std::vector<std::string>>;

constexpr double kOnCurve = 1.0e-3;
constexpr double kAlike = 0.5; // An edge needs both of its faces. One in common would also fit its neighbours.

double Between(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

/// Where a curve of a sketch comes closest to a point
struct Closest {
    double distance = std::numeric_limits<double>::max();
    Vec2 along{}; // The way that the curve runs there
    bool isLate = false; // In its second half
};

Closest ClosestOnLine(const Vec2& from, const Vec2& to, const Vec2& p) {
    const Vec2 way{to.u - from.u, to.v - from.v};
    const double length = std::hypot(way.u, way.v);
    if (length < 1.0e-9) {
        return {};
    }
    const double at = std::clamp(((p.u - from.u) * way.u + (p.v - from.v) * way.v) / (length * length), 0.0, 1.0);
    return {Between(p, {from.u + way.u * at, from.v + way.v * at}), {way.u / length, way.v / length}, at > 0.5};
}

/// A curve of the sketch, with a name that does not change with its size
struct NamedCurve {
    std::string name;
    kernel::ProfileCurve curve;
    std::vector<Vec2> points; // Along a curve that is neither straight nor round

    NamedCurve(std::string n, kernel::ProfileCurve c) : name(std::move(n)), curve(std::move(c)) {
        using Kind = kernel::SketchCurveKind;
        if (curve.kind != Kind::Line && curve.kind != Kind::Circle && curve.kind != Kind::Arc) {
            points = kernel::SampleCurve(curve, 200);
        }
    }

    [[nodiscard]] Closest To(const Vec2& p) const {
        using Kind = kernel::SketchCurveKind;
        if (curve.kind == Kind::Line) {
            return ClosestOnLine(curve.points[0], curve.points[1], p);
        }
        if (curve.kind == Kind::Circle || curve.kind == Kind::Arc) {
            return OnRound(p);
        }
        Closest best;
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (auto next = ClosestOnLine(points[i - 1], points[i], p); next.distance < best.distance) {
                next.isLate = 2 * i > points.size();
                best = next;
            }
        }
        return best;
    }

private:
    [[nodiscard]] Closest OnRound(const Vec2& p) const {
        const Vec2& center = curve.points[0];
        const double away = Between(p, center);
        if (away < 1.0e-9) {
            return {};
        }
        const Vec2 out{(p.u - center.u) / away, (p.v - center.v) / away};
        if (curve.kind == kernel::SketchCurveKind::Circle) {
            return {std::abs(away - curve.radius), {-out.v, out.u}, false};
        }
        const auto angle = [&](const Vec2& q) { return std::atan2(q.v - center.v, q.u - center.u); };
        const auto turn = [](double a) { return a < 0.0 ? a + 2.0 * std::numbers::pi : a; };
        const double whole = turn(angle(curve.points[2]) - angle(curve.points[1]));
        const double at = turn(angle(p) - angle(curve.points[1]));
        if (at <= whole) {
            return {std::abs(away - Between(center, curve.points[1])), {-out.v, out.u}, at > 0.5 * whole};
        }
        const double toStart = Between(p, curve.points[1]);
        const double toEnd = Between(p, curve.points[2]);
        return {std::min(toStart, toEnd), {-out.v, out.u}, toEnd < toStart};
    }
};

std::vector<NamedCurve> CurvesOf(const SketchData& sketch) {
    std::vector<NamedCurve> out;
    const auto all = ProfileOf(sketch); // First the curves, then the outlines of texts
    std::size_t next = 0;
    for (const auto& curve : sketch.curves) {
        if (!curve.construction && next < all.size()) {
            out.emplace_back("curve " + std::to_string(curve.id), all[next++]);
        }
    }
    for (const auto& text : sketch.texts) {
        for (std::size_t i = 0; i < text.outlines.size() && next < all.size(); ++i) {
            out.emplace_back("text " + std::to_string(text.id) + "." + std::to_string(i), all[next++]);
        }
    }
    return out;
}

/// A place on a face, seen in the sketch
struct InSketch {
    Vec2 at{};
    Vec2 normal{};
    double onwards = 0.0; // How far the normal points the way that the sketch was moved or turned
};

/// Moves places in space back into the sketch.
class BackToSketch {
public:
    static std::optional<BackToSketch> Of(const FeatureNode& f, const FeatureNode& sketch, const std::vector<NamedCurve>& curves) {
        BackToSketch out;
        out.plane_ = sketch.plane;
        out.up_ = Cross(sketch.plane.normal, sketch.plane.xDir);
        if (f.type != FeatureType::RevolveSketch) {
            return out;
        }
        const auto axis = SketchAxis(f, sketch);
        if (!axis || Length(axis.value.direction) < kTolerance || curves.empty()) {
            return std::nullopt;
        }
        out.axis_ = axis.value;
        out.axis_->direction = axis.value.direction * (1.0 / Length(axis.value.direction));
        out.aside_ = Cross(sketch.plane.normal, out.axis_->direction);
        double side = 0.0;
        for (const auto& curve : curves) {
            for (const Vec2& p : kernel::SampleCurve(curve.curve, 4)) {
                side += Dot(InSpace(out.plane_, p) - out.axis_->origin, out.aside_);
            }
        }
        out.aside_ = out.aside_ * (side < 0.0 ? -1.0 : 1.0);
        return out;
    }

    [[nodiscard]] InSketch operator()(const SurfacePlace& place) const {
        if (!axis_) {
            return Flat(place.at, place.normal, Dot(place.normal, plane_.normal));
        }
        const Vec3& way = axis_->direction;
        const Vec3 from = place.at - axis_->origin;
        const double along = Dot(from, way);
        const Vec3 out = from - way * along;
        const double radius = Length(out);
        if (radius < 1.0e-9) {
            return Flat(place.at, {}, 0.0);
        }
        const Vec3 outwards = out * (1.0 / radius);
        return Flat(axis_->origin + way * along + aside_ * radius, way * Dot(place.normal, way) + aside_ * Dot(place.normal, outwards),
                    Dot(place.normal, Cross(way, outwards)));
    }

private:
    [[nodiscard]] InSketch Flat(const Vec3& at, const Vec3& normal, double onwards) const {
        const Vec3 from = at - plane_.origin;
        return {{Dot(from, plane_.xDir), Dot(from, up_)}, {Dot(normal, plane_.xDir), Dot(normal, up_)}, onwards};
    }

    Plane3 plane_{};
    Vec3 up_{};
    std::optional<Axis3> axis_;
    Vec3 aside_{}; // From the axis to the sketch
};

/// The curve that a place comes from, and on which side of it the face is. A thin wall has faces on both sides and at the
/// ends of its curve. Nothing for a place that lies over no curve.
std::optional<std::string> CurveOver(const InSketch& place, const std::vector<NamedCurve>& curves, bool isAway) {
    const NamedCurve* nearest = nullptr;
    Closest best;
    for (const auto& curve : curves) {
        if (const auto next = curve.To(place.at); next.distance < best.distance - 1.0e-9) {
            nearest = &curve;
            best = next;
        }
    }
    if (!nearest || (!isAway && best.distance > kOnCurve)) {
        return std::nullopt;
    }
    const double left = best.along.u * place.normal.v - best.along.v * place.normal.u;
    const double size = std::hypot(place.normal.u, place.normal.v);
    const char* side = std::abs(left) < 0.5 * size ? (best.isLate ? " end" : " start") : left > 0.0 ? " left" : " right";
    return nearest->name + side;
}

std::vector<SurfacePlace> PlacesOn(const BodyRecord& body, const FaceRef& face) {
    auto places = kernel::KernelAdapter::SampleFace(body.shape, face.currentIndex, 3);
    return places.empty() ? kernel::KernelAdapter::SampleFace(body.shape, face.currentIndex, 9) : places;
}

/// The name that most of the places give, or the first one in the alphabet of several
std::string MostOften(const std::vector<std::string>& names) {
    std::map<std::string, int> counts;
    for (const auto& name : names) {
        ++counts[name];
    }
    const auto most = std::ranges::max_element(counts, {}, [](const auto& entry) { return entry.second; });
    return most == counts.end() ? std::string() : most->first;
}

const std::string kFar = "end far";
const std::string kNear = "end near";

/// The two ends of a moved sketch have no curve of their own. With several areas there are several of each, and the sides
/// that an end meets tell which one it is.
void TellEndsApart(const BodyRecord& body, Names& names) {
    std::map<int, std::size_t> places;
    for (std::size_t i = 0; i < body.faces.size(); ++i) {
        places[body.faces[i].currentIndex] = i;
    }
    const Names alone = names;
    const auto isEnd = [&](std::size_t i) { return !alone[i].empty() && (alone[i].front() == kFar || alone[i].front() == kNear); };
    std::vector<std::vector<std::string>> met(names.size());
    for (const auto& around : kernel::FacesAtEdges(body.shape)) {
        for (const int end : around) {
            for (const int side : around) {
                const auto e = places.at(end);
                const auto s = places.at(side);
                if (isEnd(e) && !isEnd(s) && !alone[s].empty()) {
                    met[e].push_back(alone[e].front() + " at " + alone[s].front());
                }
            }
        }
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        names[i].insert(names[i].end(), met[i].begin(), met[i].end());
    }
}

/// `way` is -1 for a body whose faces look into it, see LooksInwards.
Names FromSketch(const FeatureNode& f, const FeatureNode& sketch, const BodyRecord& body, const std::string& prefix, double way) {
    Names out(body.faces.size());
    const auto curves = CurvesOf(*sketch.sketch);
    const auto back = BackToSketch::Of(f, sketch, curves);
    if (!back) {
        return out;
    }
    // Walls with a thickness or a taper do not lie over their curve.
    const bool isAway = Get(f, param::kThickness, 0.0) != 0.0 || Get(f, param::kTaperDeg, 0.0) != 0.0;
    for (std::size_t i = 0; i < body.faces.size(); ++i) {
        if (!HasOwnNumber(body.faces[i].id, prefix)) {
            continue;
        }
        std::vector<std::string> found;
        for (const auto& place : PlacesOn(body, body.faces[i])) {
            const auto seen = (*back)({place.at, place.normal * way});
            const auto curve = std::abs(seen.onwards) > 0.999 ? std::nullopt : CurveOver(seen, curves, isAway);
            found.push_back(curve.value_or(seen.onwards > 0.0 ? kFar : kNear));
        }
        if (!found.empty()) {
            out[i] = {MostOften(found)};
        }
    }
    TellEndsApart(body, out);
    return out;
}

/// The points where the holes of a sketch go, with the IDs of the points.
std::vector<std::pair<std::string, Vec2>> HolePoints(const SketchData& sketch) {
    std::vector<std::pair<std::string, Vec2>> out;
    for (const Vec2& place : MarkedPlaces(sketch)) {
        const auto point = std::ranges::find_if(sketch.points, [&](const auto& p) { return Between(p.at, place) < 1.0e-9; });
        out.emplace_back(point == sketch.points.end() ? "point" : "point " + std::to_string(point->id), place);
    }
    return out;
}

/// The part of a hole that a face belongs to
std::string PartOfHole(const FeatureNode& f, const FaceRef& face, double depth, double radius) {
    const double head = Get(f, param::kHeadDiameter, 0.0);
    const bool isDeep = GetInt(f, param::kThroughAll, 0) == 0 && depth > Get(f, param::kDepth, 12.0) - kOnCurve;
    switch (face.info.surfaceType) {
    case kernel::FaceSurfaceType::Cylinder: return head > 0.0 && std::abs(2.0 * radius - head) < kOnCurve ? " head" : " wall";
    case kernel::FaceSurfaceType::Cone: return isDeep ? " tip" : " cone";
    case kernel::FaceSurfaceType::Plane: return isDeep ? " floor" : " step";
    default: return " thread";
    }
}

Names FromHoles(const FeatureNode& f, const FeatureNode& sketch, const BodyRecord& body, const std::string& prefix) {
    Names out(body.faces.size());
    const auto points = HolePoints(*sketch.sketch);
    const auto back = BackToSketch::Of(f, sketch, {});
    for (std::size_t i = 0; back && !points.empty() && i < body.faces.size(); ++i) {
        const auto places = HasOwnNumber(body.faces[i].id, prefix) ? PlacesOn(body, body.faces[i]) : std::vector<SurfacePlace>();
        if (places.empty()) {
            continue;
        }
        const Vec2 middle = (*back)({body.faces[i].info.centroid, {}}).at;
        const auto nearest = std::ranges::min_element(points, {}, [&](const auto& p) { return Between(p.second, middle); });
        const double depth = std::abs(Dot(places.front().at - sketch.plane.origin, sketch.plane.normal));
        out[i] = {nearest->first + PartOfHole(f, body.faces[i], depth, Between((*back)(places.front()).at, nearest->second))};
    }
    return out;
}

/// The faces of what the feature joined or cut away
Names FromSteps(const std::vector<ToolStep>& steps, const BodyRecord& body, const std::string& prefix) {
    Names out(body.faces.size());
    if (steps.empty()) {
        return out;
    }
    std::vector<std::size_t> made;
    std::vector<SurfacePlace> places;
    for (std::size_t i = 0; i < body.faces.size(); ++i) {
        if (HasOwnNumber(body.faces[i].id, prefix)) {
            if (const auto on = PlacesOn(body, body.faces[i]); !on.empty()) {
                made.push_back(i);
                places.push_back(on[on.size() / 2]);
            }
        }
    }
    for (std::size_t s = 0; s < steps.size(); ++s) {
        const auto found = steps[s].tool.IsNull() ? std::vector<int>() : kernel::FacesAt(steps[s].tool, places);
        for (std::size_t m = 0; m < found.size(); ++m) {
            if (found[m] >= 0 && out[made[m]].empty()) {
                out[made[m]] = {"step " + std::to_string(s) + " face " + std::to_string(found[m])};
            }
        }
    }
    return out;
}

/// The sketch of a feature whose faces can be told by it. Null for the others.
const FeatureNode* SketchBehind(const FeatureNode& f, std::span<const FeatureNode> earlier) {
    if (f.type != FeatureType::ExtrudeSketch && f.type != FeatureType::RevolveSketch && f.type != FeatureType::CutParts && f.type != FeatureType::Hole) {
        return nullptr;
    }
    const auto sketch = std::ranges::find(earlier, f.referenceFeatureId, &FeatureNode::id);
    return sketch != earlier.end() && sketch->type == FeatureType::Sketch && sketch->sketch ? &*sketch : nullptr;
}

Names FromItsSketch(const FeatureNode& f, const FeatureNode& sketch, const BodyRecord& body, double way = 1.0) {
    const auto prefix = PrefixOf(f, body, false);
    return f.type == FeatureType::Hole ? FromHoles(f, sketch, body, prefix) : FromSketch(f, sketch, body, prefix, way);
}

/// True when one of these features put walls on the outside of the body. The faces that it had then look into the hollow.
bool LooksInwards(std::span<const FeatureNode> later, const std::string& body) {
    return std::ranges::count_if(later, [&](const FeatureNode& f) {
               return f.type == FeatureType::Shell && IsActive(f) && f.targetBodyId == body && Get(f, param::kThickness, 0.0) > 0.0;
           }) % 2 == 1;
}

bool IsKnown(const Names& names) {
    return std::ranges::any_of(names, [](const auto& from) { return !from.empty(); });
}

/// A face that a later feature divides has ".s" and a number after its name.
std::string Undivided(const std::string& id) {
    return id.substr(0, id.find(".s"));
}

/// A face that another body divides gives several with the same origin. The faces of that body beside them tell which is
/// which.
void TellPiecesApart(const BodyRecord& body, Names& names) {
    std::map<std::vector<std::string>, int> counts;
    std::map<int, std::size_t> places;
    for (std::size_t i = 0; i < body.faces.size(); ++i) {
        places[body.faces[i].currentIndex] = i;
        ++counts[names[i]];
    }
    const Names alone = names;
    for (const auto& around : kernel::FacesAtEdges(body.shape)) {
        for (const int piece : around) {
            const auto p = places.at(piece);
            for (const int other : around) {
                const auto o = places.at(other);
                if (!alone[p].empty() && counts.at(alone[p]) > 1 && alone[o].empty()) {
                    names[p].push_back("beside " + Undivided(body.faces[o].id));
                }
            }
        }
    }
    for (auto& from : names) {
        std::ranges::sort(from);
        from.erase(std::ranges::unique(from).begin(), from.end());
    }
}

/// The names of the faces at each edge, as they were before later features divided them.
Names AroundEdges(const BodyRecord& body) {
    Names out = Beside(body);
    for (auto& around : out) {
        std::ranges::transform(around, around.begin(), Undivided);
        std::ranges::sort(around);
    }
    return out;
}

void KeepAll(FeatureNode& f, Names origins, BodyRecord& body) {
    if (IsKnown(origins)) {
        TellPiecesApart(body, origins);
        EditBoth(body.faces, body.usedIds,
                 [&](auto& faces, auto& usedIds) { Keep(f, faces, origins, {PrefixOf(f, body, false)}, usedIds); });
        const Names around = AroundEdges(body); // By the names that the faces have now
        EditBoth(body.edges, body.usedIds,
                 [&](auto& edges, auto& usedIds) { Keep(f, edges, around, {PrefixOf(f, body, true), true, kAlike}, usedIds); });
    }
}

} // namespace

void KeepOrigins(FeatureNode& f, std::span<const FeatureNode> earlier, const std::vector<ToolStep>& steps, BodyRecord& body) {
    const auto* sketch = SketchBehind(f, earlier);
    KeepAll(f, sketch ? FromItsSketch(f, *sketch, body) : FromSteps(steps, body, PrefixOf(f, body, false)), body);
}

void KeepToolNames(FeatureNode& f, const BodyRecord& tool, BodyRecord& body) {
    Names origins = FromSteps({{kernel::BooleanOp::Fuse, tool.shape}}, body, PrefixOf(f, body, false));
    const std::string start = "step 0 face ";
    for (auto& from : origins) {
        if (!from.empty()) {
            from = {std::ranges::find(tool.faces, std::stoi(from.front().substr(start.size())), &FaceRef::currentIndex)->id};
        }
    }
    KeepAll(f, std::move(origins), body);
}

bool ReadOrigins(std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies) {
    bool isNew = false;
    for (std::size_t n = 0; n < features.size(); ++n) {
        FeatureNode& f = features[n];
        const auto* sketch = IsActive(f) && f.madeNames.empty() ? SketchBehind(f, std::span(features).first(n)) : nullptr;
        std::vector<std::string> changed = f.type == FeatureType::CutParts ? f.toolBodyIds : std::vector<std::string>();
        changed.push_back(f.targetBodyId.empty() ? f.outputBodyId : f.targetBodyId);
        for (const auto& body : bodies) {
            if (!sketch || std::ranges::find(changed, body.id) == changed.end()) {
                continue;
            }
            Names origins = FromItsSketch(f, *sketch, body, LooksInwards(std::span(features).subspan(n + 1), body.id) ? -1.0 : 1.0);
            if (!IsKnown(origins)) {
                continue;
            }
            TellPiecesApart(body, origins);
            Read(f, body.faces.Get(), origins, {PrefixOf(f, body, false)});
            // A later feature may have put a face of its own at an edge, which was not there when this one made it.
            Names beside = AroundEdges(body);
            for (auto& around : beside) {
                const bool isLater = std::ranges::any_of(around, [&](const std::string& face) {
                    return std::any_of(features.begin() + static_cast<std::ptrdiff_t>(n) + 1, features.end(),
                                       [&](const FeatureNode& later) { return face.starts_with(PrefixOf(later, body, false)); });
                });
                if (isLater) {
                    around.clear();
                }
            }
            Read(f, body.edges.Get(), beside, {PrefixOf(f, body, true), true, kAlike});
            isNew = true;
        }
        // In the order in which they were given. Names with the same origin are told apart by it.
        std::ranges::stable_sort(f.madeNames, {}, [](const MadeName& name) { return std::pair(name.id.size(), name.id); });
    }
    return isNew;
}

} // namespace spark3d::document
