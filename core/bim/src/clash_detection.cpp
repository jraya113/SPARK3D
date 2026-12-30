#include "spark3d/bim/site_parts.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include "shape_distance.hpp"
#include "shape_overlap.hpp"
#include "spark3d/bim/coordination.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/spatial_index.hpp"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>
#include <string_view>

namespace spark3d::bim {

namespace {

/// Parts of the bearing frame and the shell. Builders let these into each other: a wall ends in the floor above it,
/// a column stands in a wall, a beam lies in a floor.
bool IsFabric(IfcElementType type) {
    using enum IfcElementType;
    switch (type) {
    case Wall:
    case Slab:
    case Column:
    case Beam:
    case Footing:
    case Roof:
        return true;
    default:
        return false;
    }
}

bool IsRun(IfcElementType type) {
    return type == IfcElementType::Duct || type == IfcElementType::Pipe;
}

/// The part's ID without the number of the piece, as BimAuthoring::AddMepRun gives it
std::string_view RunOf(const std::string& id) {
    const auto at = id.rfind("_SEG_");
    return at == std::string::npos ? std::string_view{} : std::string_view(id).substr(0, at);
}

double PartInside(const Aabb3& region, const Aabb3& box) {
    const double volume = box.Volume();
    return volume > 0.0 ? region.Volume() / volume : 0.0;
}

/// True when no overlap of the two parts can be a mistake, so that nothing has to be calculated
bool AreAlwaysJoined(const IfcElement& a, const IfcElement& b) {
    // Bars lie within a part that is looked at itself, and bolts go through what they hold.
    const auto isWithin = [](const IfcElement& each) { return IsDetail(each) && (each.type == IfcElementType::Rebar || each.ifcClass == "IFCMECHANICALFASTENER"); };
    if (isWithin(a) || isWithin(b) || (!a.hostGlobalId.empty() && a.hostGlobalId == b.hostGlobalId && IsDetail(a) && IsDetail(b))) {
        return true;
    }
    return a.hostGlobalId == b.globalId || b.hostGlobalId == a.globalId || (a.type != b.type && IsFabric(a.type) && IsFabric(b.type));
}

/// True where the overlap is the way the two parts are joined, not a mistake
bool IsJoint(const IfcElement& a, const IfcElement& b, const Aabb3& region) {
    // Two parts of the same kind in the same place are one part too many.
    if (a.type == b.type && std::max(PartInside(region, a.bounds), PartInside(region, b.bounds)) > 0.5) {
        return false;
    }
    if (IsFabric(a.type) && IsFabric(b.type)) {
        return true;
    }
    const auto stairOn = [](const IfcElement& stair, const IfcElement& other) {
        return stair.type == IfcElementType::Stair && (other.type == IfcElementType::Slab || other.type == IfcElementType::Beam);
    };
    if (stairOn(a, b) || stairOn(b, a)) {
        return true;
    }
    // A window over the whole height ends in the floors
    const auto glassOn = [](const IfcElement& glass, const IfcElement& other) {
        return (glass.type == IfcElementType::Window || glass.type == IfcElementType::Door) && other.type == IfcElementType::Slab;
    };
    if (glassOn(a, b) || glassOn(b, a)) {
        return region.SizeZ() < 0.5;
    }
    return IsRun(a.type) && a.type == b.type && !RunOf(a.globalId).empty() && RunOf(a.globalId) == RunOf(b.globalId);
}

ClashIssue IssueFor(const IfcElement& a, const IfcElement& b, const Aabb3& region) {
    ClashIssue issue;
    issue.elementAGlobalId = a.globalId;
    issue.elementBGlobalId = b.globalId;
    issue.elementAName = a.name;
    issue.elementBName = b.name;
    issue.disciplineA = a.discipline;
    issue.disciplineB = b.discipline;
    issue.penetrationDepthMeters = std::max(0.0, std::min({region.SizeX(), region.SizeY(), region.SizeZ()}));
    issue.midpoint = region.Center();
    std::ostringstream desc;
    desc << ToDisciplineLabel(a.discipline) << " (" << a.name << ") clashes with " << ToDisciplineLabel(b.discipline) << " (" << b.name
         << ") depth=" << std::fixed << std::setprecision(3) << issue.penetrationDepthMeters << " m";
    issue.description = desc.str();
    return issue;
}

/// What is torn down is gone before the new parts come.
bool AreNeverTogether(const IfcElement& a, const IfcElement& b) {
    if (IsSitePart(a) || IsSitePart(b)) {
        return true; // The ground is dug out for the building.
    }
    return (a.phase == BimPhase::Demolished && b.phase == BimPhase::NewConstruction) || (b.phase == BimPhase::Demolished && a.phase == BimPhase::NewConstruction);
}

/// The first rule that is about both parts, with the largest clearance of all such rules
struct Judged {
    const CollisionRule* rule = nullptr;
    double clearance = 0.0;
};

Judged Judge(const std::vector<CollisionRule>& rules, const IfcElement& a, const IfcElement& b) {
    Judged out;
    for (const auto& rule : rules) {
        const bool isAbout = (rule.first.Takes(a) && rule.second.Takes(b)) || (rule.first.Takes(b) && rule.second.Takes(a));
        if (!rule.isOn || !isAbout || (!rule.sameTradeToo && a.discipline == b.discipline)) {
            continue;
        }
        if (!out.rule || rule.clearance > out.clearance) {
            out = {&rule, rule.clearance};
        }
    }
    return out;
}

Aabb3 CommonBounds(const Aabb3& a, const Aabb3& b) {
    return {{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y), std::max(a.min.z, b.min.z)},
            {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y), std::min(a.max.z, b.max.z)}};
}

} // namespace

std::vector<ClashIssue> IfcDocument::DetectClashes(bool crossDisciplineOnly, double clearanceToleranceMeters) const {
    BimSpatialIndex index;
    index.Build(elements_);
    OverlapFinder overlaps;
    std::vector<ClashIssue> clashes;
    for (std::size_t i = 0; i < elements_.size(); ++i) {
        const auto& a = elements_[i];
        if (a.type == IfcElementType::Space) {
            continue;
        }
        const double wider = clearanceToleranceMeters;
        const Aabb3 reach{{a.bounds.min.x - wider, a.bounds.min.y - wider, a.bounds.min.z - wider},
                          {a.bounds.max.x + wider, a.bounds.max.y + wider, a.bounds.max.z + wider}};
        auto near = index.QueryAabb(reach);
        std::sort(near.begin(), near.end());
        for (const std::size_t j : near) {
            const auto& b = elements_[j];
            if (j <= i || b.type == IfcElementType::Space || (crossDisciplineOnly && a.discipline == b.discipline) || AreAlwaysJoined(a, b) ||
                AreNeverTogether(a, b)) {
                continue;
            }
            // Parts that are closer than a wanted clearance are judged by their bounds.
            const auto overlap = overlaps.Find(a, b);
            const Aabb3 region = overlap ? *overlap : CommonBounds(a.bounds, b.bounds);
            if ((!overlap && clearanceToleranceMeters <= 0.0) || IsJoint(a, b, region)) {
                continue;
            }
            clashes.push_back(IssueFor(a, b, region));
            clashes.back().id = "CLASH-" + std::to_string(clashes.size());
        }
    }
    return clashes;
}

std::vector<FoundCollision> FindCollisions(const IfcDocument& building, const Coordination& by) {
    const auto& parts = building.Elements();
    double widest = 0.0;
    for (const auto& rule : by.rules) {
        widest = rule.isOn ? std::max(widest, rule.clearance) : widest;
    }
    std::map<std::pair<std::string_view, std::string_view>, const AcceptedCollision*> accepted;
    for (const auto& each : by.accepted) {
        accepted[{each.first, each.second}] = &each;
    }
    BimSpatialIndex index;
    index.Build(parts);
    OverlapFinder overlaps;
    std::vector<FoundCollision> all;
    const auto check = [&](const IfcElement& a, const IfcElement& b) {
        const bool isBetweenLinked = IsLinkedPart(a.globalId) && IsLinkedPart(b.globalId); // Others check these.
        if (b.type == IfcElementType::Space || isBetweenLinked || AreAlwaysJoined(a, b) || AreNeverTogether(a, b)) {
            return;
        }
        const Judged judged = Judge(by.rules, a, b);
        if (!judged.rule || !a.bounds.Intersects(b.bounds, judged.clearance)) {
            return;
        }
        FoundCollision found;
        const auto overlap = overlaps.Find(a, b);
        if (overlap) {
            if (IsJoint(a, b, *overlap)) {
                return;
            }
            found.issue = IssueFor(a, b, *overlap);
            found.depth = found.issue.penetrationDepthMeters;
        } else {
            const auto gap = judged.clearance > 0.0 ? GapBetween(a, b, judged.clearance) : std::nullopt;
            if (!gap || IsJoint(a, b, CommonBounds(a.bounds, b.bounds))) {
                return;
            }
            found.issue = IssueFor(a, b, {gap->at, gap->at});
            found.depth = -gap->distance;
        }
        found.issue.id = "CLASH-" + std::to_string(all.size() + 1);
        found.rule = judged.rule->name;
        found.clearance = judged.clearance;
        const std::pair<std::string_view, std::string_view> pair = std::minmax<std::string_view>(a.globalId, b.globalId);
        if (const auto known = accepted.find(pair); known != accepted.end()) {
            constexpr double kSame = 0.01; // Meters
            found.isAccepted = found.depth <= known->second->depth + kSame;
            found.note = known->second->note;
        }
        all.push_back(std::move(found));
    };
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& box = parts[i].bounds;
        if (parts[i].type == IfcElementType::Space) {
            continue;
        }
        auto near = index.QueryAabb({{box.min.x - widest, box.min.y - widest, box.min.z - widest}, {box.max.x + widest, box.max.y + widest, box.max.z + widest}});
        std::sort(near.begin(), near.end());
        for (const std::size_t j : near) {
            if (j > i) {
                check(parts[i], parts[j]);
            }
        }
    }
    return all;
}

} // namespace spark3d::bim
