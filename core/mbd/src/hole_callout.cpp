#include "spark3d/mbd/hole_callout.hpp"

#include "math.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::mbd {

using namespace math;

namespace {

/// How far a face reaches along the axis of the hole
std::pair<double, double> ReachOf(const Feature& face, const Feature& wall) {
    std::pair out{0.0, 0.0};
    bool isFirst = true;
    for (const auto& p : face.outline) {
        const double at = Dot(Sub(p, wall.point), wall.direction);
        out = isFirst ? std::pair{at, at} : std::pair{std::min(out.first, at), std::max(out.second, at)};
        isFirst = false;
    }
    return out;
}

bool IsSame(const drawing::Hole& a, const drawing::Hole& b) {
    const auto near = [](double x, double y) { return std::abs(x - y) < 1.0e-3; };
    return near(a.diameter, b.diameter) && near(a.depth, b.depth) && near(a.boreDiameter, b.boreDiameter) && near(a.boreDepth, b.boreDepth) &&
           near(a.sinkDiameter, b.sinkDiameter) && near(a.sinkAngle, b.sinkAngle) && a.thread == b.thread && near(a.threadDepth, b.threadDepth);
}

} // namespace

std::vector<std::string> HoleLines(const drawing::Hole& hole, double unit, drawing::DimensionStandard standard) {
    auto out = drawing::HoleTexts(hole, unit, standard);
    out.front().erase(0, std::min(out.front().find(' '), out.front().size())); // The size itself writes the diameter.
    if (hole.sinkDiameter > 0.0 && hole.sinkAngle > 0.0) {
        const auto sink = std::find_if(out.begin() + 1, out.end(), [](const auto& line) { return line.starts_with("\u2335") || line.starts_with("C'SINK"); });
        if (sink != out.end()) {
            *sink += " X " + drawing::NumberText(hole.sinkAngle, 1) + "\u00b0";
        }
    }
    return out;
}

std::string HoleLine(const drawing::Hole& hole, double unit, drawing::DimensionStandard standard) {
    std::string out;
    for (const auto& line : HoleLines(hole, unit, standard)) {
        out += out.empty() ? line.substr(std::min(line.find_first_not_of(' '), line.size())) : " / " + line;
    }
    return out;
}

std::vector<Reference> EqualHoles(const Reference& wall, const PartFeatures& part) {
    std::vector<Reference> out;
    const auto* hole = part.HoleAt(wall);
    const auto* own = part.Find(wall);
    if (!hole || !own) {
        return out;
    }
    std::vector<const Feature*> known{own};
    for (const auto& face : part.Faces()) {
        const auto* feature = face.body == wall.body ? part.Find(face) : nullptr;
        if (!feature || feature->shape != Feature::Shape::Cylinder || !feature->inside || std::abs(feature->radius - own->radius) > 1.0e-3 ||
            !Parallel(feature->direction, own->direction) ||
            std::any_of(known.begin(), known.end(), [&](const auto* each) { return SameRoundFeature(*each, *feature); })) {
            continue;
        }
        if (const auto* other = part.HoleAt(face); other && IsSame(*hole, *other)) {
            known.push_back(feature);
            out.push_back(face);
        }
    }
    return out;
}

Annotation OnEqualHoles(Annotation annotation, const PartFeatures& part) {
    if (const auto* hole = annotation.also.empty() ? nullptr : WholeHoleOf(annotation, part)) {
        std::erase_if(annotation.also, [&](const Reference& wall) {
            const auto* other = part.HoleAt(wall);
            return other && !IsSame(*hole, *other);
        });
    }
    return annotation;
}

std::optional<Vec3> RimOfHole(const Annotation& annotation, const Vec3& at, const PartFeatures& part) {
    const auto* hole = WholeHoleOf(annotation, part);
    if (!hole || (hole->boreDiameter <= 0.0 && hole->sinkDiameter <= 0.0)) {
        return std::nullopt;
    }
    const auto& wall = annotation.on.front();
    const auto step = StepOfHole(wall, hole->boreDiameter > 0.0 ? Feature::Shape::Cylinder : Feature::Shape::Cone, part);
    if (!step) {
        return std::nullopt;
    }
    const auto& own = *part.Find(wall);
    const auto inner = ReachOf(own, own);
    const auto outer = ReachOf(*part.Find(*step), own);
    const double height = outer.first + outer.second > inner.first + inner.second ? outer.second : outer.first;
    const auto outward = [&](const Vec3& to) {
        const Vec3 from = Sub(to, own.point);
        return Sub(from, Mul(own.direction, Dot(from, own.direction)));
    };
    Vec3 aside = outward(at);
    if (Length(aside) < 1.0e-6) { // The text stands on the axis.
        aside = outward(annotation.tip);
    }
    const double radius = 0.5 * std::max(hole->boreDiameter, hole->sinkDiameter);
    return part.Nearest(*step, Add(Add(own.point, Mul(own.direction, height)), Mul(Unit(aside), radius)));
}

std::vector<Reference> FacesOfHole(const Reference& wall, const PartFeatures& part) {
    const auto* hole = part.HoleAt(wall);
    const auto* own = part.Find(wall);
    if (!hole || !own) {
        return {};
    }
    constexpr double kNear = 2.0e-3;
    const double widest = 0.5 * std::max({hole->diameter, hole->boreDiameter, hole->sinkDiameter}) + kNear;
    std::vector<std::pair<Reference, std::pair<double, double>>> open;
    for (const auto& face : part.Faces()) {
        const auto* feature = face.body == wall.body ? part.Find(face) : nullptr;
        if (!feature || feature->outline.empty()) {
            continue;
        }
        const bool isRound = (feature->shape == Feature::Shape::Cylinder || feature->shape == Feature::Shape::Cone) && feature->inside;
        const bool isFlat = feature->shape == Feature::Shape::Plane;
        const bool isInside = (isRound || isFlat) && Parallel(feature->direction, own->direction) &&
                              std::all_of(feature->outline.begin(), feature->outline.end(), [&](const Vec3& p) { return FromAxis(p, own->point, own->direction) < widest; });
        if (isInside && (isFlat || FromAxis(feature->point, own->point, own->direction) < kNear)) {
            open.emplace_back(face, ReachOf(*feature, *own));
        }
    }
    // What touches the wall, and what touches that. The same axis may have another hole on the other side of the part.
    std::vector<Reference> out;
    auto reach = ReachOf(*own, *own);
    for (bool again = true; again;) {
        again = false;
        for (auto it = open.begin(); it != open.end();) {
            const auto& [low, high] = it->second;
            if (low > reach.second + kNear || high < reach.first - kNear) {
                ++it;
                continue;
            }
            reach = {std::min(reach.first, low), std::max(reach.second, high)};
            out.push_back(it->first);
            it = open.erase(it);
            again = true;
        }
    }
    return out;
}

std::optional<Reference> StepOfHole(const Reference& wall, Feature::Shape shape, const PartFeatures& part) {
    const auto* hole = part.HoleAt(wall);
    const auto* own = part.Find(wall);
    for (const auto& face : hole ? FacesOfHole(wall, part) : std::vector<Reference>{}) {
        const auto& feature = *part.Find(face);
        if (feature.shape != shape || face == wall) {
            continue;
        }
        double widest = 0.0;
        for (const auto& p : feature.outline) {
            widest = std::max(widest, 2.0 * FromAxis(p, own->point, own->direction));
        }
        // The tip of a drill is a cone as well, and no wider than the hole.
        if (std::abs(widest - (shape == Feature::Shape::Cone ? hole->sinkDiameter : hole->boreDiameter)) < 4.0e-3) {
            return face;
        }
    }
    return std::nullopt;
}

} // namespace spark3d::mbd
