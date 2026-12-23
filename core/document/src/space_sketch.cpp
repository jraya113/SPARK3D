#include "spark3d/document/space_sketch.hpp"

#include "spark3d/kernel/space_curves.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace spark3d::document {
namespace {

template <typename Items>
auto Find(Items& items, int id) -> decltype(&items.front()) {
    const auto it = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

bool IsFinite(const kernel::Vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/// Which way a line runs, away from one of its points or towards it.
std::optional<kernel::Vec3> Direction(const SpaceSketch& sketch, const SpaceCurve& line, int point, bool away) {
    if (line.kind != SpaceCurveKind::Line || (line.points.front() != point && line.points.back() != point)) {
        return std::nullopt;
    }
    const auto& here = FindPoint(sketch, point)->at;
    const auto& there = FindPoint(sketch, line.points.front() == point ? line.points.back() : line.points.front())->at;
    const double sense = away ? 1.0 : -1.0;
    return kernel::Vec3{(there.x - here.x) * sense, (there.y - here.y) * sense, (there.z - here.z) * sense};
}

std::string CheckRule(const SpaceSketch& sketch, const SpaceConstraint& c) {
    const auto* a = FindCurve(sketch, c.a);
    const auto* b = FindCurve(sketch, c.b);
    if (!a || (NeedsTwoCurves(c.rule) && (!b || a == b))) {
        return "A constraint of the 3D sketch has lost its line";
    }
    if (c.rule == SpaceRule::Tangent) {
        if (a->kind != SpaceCurveKind::Spline || b->kind != SpaceCurveKind::Line) {
            return "Tangent needs a spline and a line";
        }
        const bool meets = Direction(sketch, *b, a->points.front(), true) || Direction(sketch, *b, a->points.back(), true);
        return meets ? std::string() : "Tangent needs a line that starts where the spline ends";
    }
    if (a->kind != SpaceCurveKind::Line || (b && b->kind != SpaceCurveKind::Line)) {
        return "This constraint is for straight lines only";
    }
    if (c.rule == SpaceRule::Length && !(c.value > 0.0 && std::isfinite(c.value))) {
        return "A length must be larger than zero";
    }
    if (c.rule == SpaceRule::Angle && !(c.value > 0.0 && c.value < 180.0)) {
        return "An angle must be between 0 and 180 degrees";
    }
    return {};
}

} // namespace

const SpacePoint* FindPoint(const SpaceSketch& sketch, int id) {
    return Find(sketch.points, id);
}
SpacePoint* FindPoint(SpaceSketch& sketch, int id) {
    return Find(sketch.points, id);
}
const SpaceCurve* FindCurve(const SpaceSketch& sketch, int id) {
    return Find(sketch.curves, id);
}

bool HasSize(SpaceRule rule) {
    return rule == SpaceRule::Length || rule == SpaceRule::Angle;
}
bool NeedsTwoCurves(SpaceRule rule) {
    return rule != SpaceRule::AlongX && rule != SpaceRule::AlongY && rule != SpaceRule::AlongZ && rule != SpaceRule::Length;
}

std::string CheckSpaceSketch(const SpaceSketch& sketch) {
    std::set<int> ids;
    const auto isNew = [&](int id) { return id > 0 && id < sketch.nextId && ids.insert(id).second; };
    for (const auto& p : sketch.points) {
        if (!isNew(p.id) || !IsFinite(p.at) || !(p.bend >= 0.0) || !std::isfinite(p.bend)) {
            return "A point of the 3D sketch is damaged";
        }
    }
    for (const auto& c : sketch.curves) {
        const bool isWhole = c.points.size() == 2 || (c.points.size() > 2 && c.kind == SpaceCurveKind::Spline);
        if (!isNew(c.id) || !isWhole || std::any_of(c.points.begin(), c.points.end(), [&](int id) { return !FindPoint(sketch, id); }) ||
            std::adjacent_find(c.points.begin(), c.points.end()) != c.points.end()) {
            return "A line of the 3D sketch is damaged";
        }
        if (c.points.size() == 3 && c.points.front() == c.points.back()) {
            return "A closed spline needs three different points";
        }
    }
    for (const auto& c : sketch.constraints) {
        if (!isNew(c.id)) {
            return "A constraint of the 3D sketch is damaged";
        }
        if (auto error = CheckRule(sketch, c); !error.empty()) {
            return error;
        }
    }
    return {};
}

void Remove(SpaceSketch& sketch, const std::vector<int>& ids) {
    const auto isGone = [&](int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    std::set<int> loose; // Points of the curves that go
    std::erase_if(sketch.curves, [&](SpaceCurve& c) {
        const bool goes = isGone(c.id);
        if (c.kind == SpaceCurveKind::Spline && !goes) {
            // A spline goes on without the point.
            const bool wasClosed = c.points.front() == c.points.back();
            const auto before = c.points.size();
            std::erase_if(c.points, isGone);
            if (c.points.size() == before) {
                return false;
            }
            if (wasClosed && !c.points.empty() && c.points.front() != c.points.back()) {
                c.points.push_back(c.points.front());
            }
            const std::size_t least = !c.points.empty() && c.points.front() == c.points.back() ? 4 : 2;
            if (c.points.size() >= least) {
                return false;
            }
        } else if (!goes && std::none_of(c.points.begin(), c.points.end(), isGone)) {
            return false;
        }
        loose.insert(c.points.begin(), c.points.end());
        return true;
    });
    for (const auto& c : sketch.curves) {
        for (const int id : c.points) {
            loose.erase(id);
        }
    }
    std::erase_if(sketch.points, [&](const auto& p) { return isGone(p.id) || loose.contains(p.id); });
    std::erase_if(sketch.constraints, [&](const auto& c) { return isGone(c.id) || !CheckRule(sketch, c).empty(); });
}

kernel::Result<kernel::Shape> CurvesOf(const SpaceSketch& sketch) {
    std::vector<kernel::SpaceLine> lines;
    std::vector<kernel::SpaceBend> bends;
    for (const auto& c : sketch.curves) {
        if (c.construction) {
            continue;
        }
        kernel::SpaceLine line;
        line.smooth = c.kind == SpaceCurveKind::Spline && c.points.size() > 2;
        for (const int id : c.points) {
            line.points.push_back(FindPoint(sketch, id)->at);
        }
        for (const auto& rule : sketch.constraints) {
            if (rule.rule != SpaceRule::Tangent || rule.a != c.id) {
                continue;
            }
            const auto& other = *FindCurve(sketch, rule.b);
            line.smooth = true;
            if (const auto along = Direction(sketch, other, c.points.front(), false)) {
                line.startDirection = along;
            } else {
                line.endDirection = Direction(sketch, other, c.points.back(), true);
            }
        }
        lines.push_back(std::move(line));
    }
    for (const auto& p : sketch.points) {
        const auto uses = std::count_if(sketch.curves.begin(), sketch.curves.end(), [&](const auto& c) {
            return !c.construction && std::find(c.points.begin(), c.points.end(), p.id) != c.points.end();
        });
        if (p.bend > 0.0 && uses > 1) {
            bends.push_back({p.at, p.bend});
        }
    }
    return kernel::MakeSpaceCurves(lines, bends);
}

} // namespace spark3d::document
