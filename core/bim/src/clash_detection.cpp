#include "spark3d/bim/ifc_document.hpp"

#include "shape_overlap.hpp"
#include "spark3d/bim/spatial_index.hpp"

#include <algorithm>
#include <iomanip>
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
            if (j <= i || b.type == IfcElementType::Space || (crossDisciplineOnly && a.discipline == b.discipline) || AreAlwaysJoined(a, b)) {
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

} // namespace spark3d::bim
