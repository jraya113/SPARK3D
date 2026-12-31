// Joins the changes of two people in one building.
#include "spark3d/bim/shared_building.hpp"

#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kSame = 1.0e-5; // Meters. Saved files round.
constexpr const char* kChanged = "changed";
constexpr const char* kDeleted = "deleted";

bool IsNear(double a, double b) {
    return std::abs(a - b) <= kSame;
}

bool IsNear(const Vec3& a, const Vec3& b) {
    return IsNear(a.x, b.x) && IsNear(a.y, b.y) && IsNear(a.z, b.z);
}

template <class Each>
bool IsNear(const std::vector<Each>& a, const std::vector<Each>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& p, const auto& q) { return IsNear(p, q); });
}

bool IsNear(const PartForm& a, const PartForm& b) {
    return IsNear(a.line, b.line) && IsNear(a.outline, b.outline) && IsNear(a.width, b.width) && IsNear(a.height, b.height) && IsNear(a.slopes, b.slopes) &&
           a.steps == b.steps && IsNear(a.frame, b.frame) && IsNear(a.across, b.across) && IsNear(a.up, b.up) && a.section.name == b.section.name &&
           IsNear(a.section.edges, b.section.edges) && a.isRound == b.isRound && IsNear(a.turn, b.turn);
}

bool IsSameShape(const std::shared_ptr<const ElementMesh>& a, const std::shared_ptr<const ElementMesh>& b) {
    if (!a || !b || a == b) {
        return a == b;
    }
    return a->triangles == b->triangles && a->colors == b->colors && IsNear(a->points, b->points);
}

bool IsSamePlace(const IfcElement& a, const IfcElement& b) {
    if (a.form || b.form) {
        return a.form && b.form && IsNear(*a.form, *b.form);
    }
    if (IsSitePart(a) && IsSitePart(b)) {
        return true; // Made from its properties
    }
    return IsNear(a.bounds.min, b.bounds.min) && IsNear(a.bounds.max, b.bounds.max) && IsSameShape(a.shape, b.shape);
}

bool IsSameAxis(const IfcGridLine& a, const IfcGridLine& b) {
    return IsNear(a.start, b.start) && IsNear(a.end, b.end);
}

/// The size and the place in meters, as far as they differ from those of the other copy
std::string PlaceText(const IfcElement& part, const IfcElement& other) {
    const auto text = [](double value) { return NumberText(std::round(value * 1000.0) / 1000.0); };
    const auto sizeOf = [](const Aabb3& box) { return Vec3{box.SizeX(), box.SizeY(), box.SizeZ()}; };
    const Vec3 size = sizeOf(part.bounds);
    const Vec3& at = part.bounds.min;
    std::string out;
    if (!IsNear(size, sizeOf(other.bounds))) {
        out = text(size.x) + " x " + text(size.y) + " x " + text(size.z) + " m";
    }
    if (!IsNear(at, other.bounds.min)) {
        out += (out.empty() ? "at " : ", at ") + text(at.x) + " / " + text(at.y) + " / " + text(at.z) + " m";
    }
    return out.empty() ? kChanged : out;
}

std::set<std::string> SystemsOf(const IfcElement& part) {
    return {part.systems.begin(), part.systems.end()};
}

/// What has to be decided, and what was
class Choices {
public:
    Choices(const std::set<std::string>& takeTheirs, std::vector<MergeConflict>& found) : takeTheirs_(takeTheirs), found_(found) {
    }
    /// True for theirs
    bool TakesTheirs(MergeConflict conflict) {
        const bool takes = takeTheirs_.contains(conflict.id);
        found_.push_back(std::move(conflict));
        return takes;
    }

private:
    const std::set<std::string>& takeTheirs_;
    std::vector<MergeConflict>& found_;
};

/// Each field of a part by itself, so that one person can move a wall while another gives it a material
class PartMerger {
public:
    PartMerger(const IfcElement& base, const IfcElement& mine, const IfcElement& theirs, Choices& choices)
        : base_(base), mine_(mine), theirs_(theirs), out_(theirs), choices_(choices) {
    }

    IfcElement Merge() {
        Text(&IfcElement::name, "name");
        Text(&IfcElement::materialName, "material");
        Text(&IfcElement::familyTypeId, "type");
        Text(&IfcElement::levelGlobalId, "level");
        Text(&IfcElement::hostGlobalId, "wall");
        Text(&IfcElement::ifcClass, "kind");
        Value(&IfcElement::type, "kind");
        Value(&IfcElement::discipline, "trade");
        Value(&IfcElement::phase, "phase");
        Value(&IfcElement::color, "color");
        MergePlace();
        MergeProperties();
        MergeSystems();
        return std::move(out_);
    }

private:
    bool Chooses(const std::string& what, const std::string& mine, const std::string& theirs) {
        return !choices_.TakesTheirs({theirs_.globalId, theirs_.name, what, mine, theirs});
    }
    /// Whether mine counts
    template <class Kind>
    bool IsMine(const Kind& base, const Kind& mine, const Kind& theirs, const std::string& what, const std::string& myText, const std::string& theirText) {
        return mine != base && mine != theirs && (theirs == base || Chooses(what, myText, theirText));
    }
    void Text(std::string IfcElement::* field, const char* what) {
        if (IsMine(base_.*field, mine_.*field, theirs_.*field, what, mine_.*field, theirs_.*field)) {
            out_.*field = mine_.*field;
        }
    }
    template <class Kind>
    void Value(Kind IfcElement::* field, const char* what) {
        if (IsMine(base_.*field, mine_.*field, theirs_.*field, what, kChanged, kChanged)) {
            out_.*field = mine_.*field;
        }
    }
    void MergePlace() {
        if (IsSamePlace(base_, mine_) || IsSamePlace(mine_, theirs_)) {
            return;
        }
        if (IsSamePlace(base_, theirs_) || Chooses("place or size", PlaceText(mine_, theirs_), PlaceText(theirs_, mine_))) {
            out_.bounds = mine_.bounds;
            out_.shape = mine_.shape;
            out_.form = mine_.form;
        }
    }
    void MergeProperties() {
        std::set<std::string> names;
        for (const auto* part : {&base_, &mine_, &theirs_}) {
            for (const auto& [name, value] : part->properties) {
                names.insert(name);
            }
        }
        const auto of = [](const IfcElement& part, const std::string& name) {
            const auto found = part.properties.find(name);
            return found == part.properties.end() ? std::optional<std::string>() : std::optional(found->second);
        };
        for (const auto& name : names) {
            const auto mine = of(mine_, name);
            const auto theirs = of(theirs_, name);
            if (!IsMine(of(base_, name), mine, theirs, name, mine.value_or(kDeleted), theirs.value_or(kDeleted))) {
                continue;
            }
            if (mine) {
                out_.properties[name] = *mine;
            } else {
                out_.properties.erase(name);
            }
        }
    }
    void MergeSystems() {
        const auto base = SystemsOf(base_);
        const auto mine = SystemsOf(mine_);
        std::erase_if(out_.systems, [&](const auto& each) { return base.contains(each) && !mine.contains(each); });
        for (const auto& each : mine_.systems) {
            if (!base.contains(each) && std::find(out_.systems.begin(), out_.systems.end(), each) == out_.systems.end()) {
                out_.systems.push_back(each);
            }
        }
    }

    const IfcElement& base_;
    const IfcElement& mine_;
    const IfcElement& theirs_;
    IfcElement out_;
    Choices& choices_;
};

/// How to join things of one kind
template <class Each>
struct Kind {
    std::function<std::string(const Each&)> id;
    std::function<std::string(const Each&)> name;
    std::function<bool(const Each&, const Each&)> isSame;
    /// Both have it, and at least two of the three differ.
    std::function<Each(const Each* base, const Each& mine, const Each& theirs)> both;
};

template <class Each>
class ListMerger {
public:
    ListMerger(Kind<Each> kind, Choices& choices) : kind_(std::move(kind)), choices_(choices) {
    }

    std::vector<Each> Merge(const std::vector<Each>& base, const std::vector<Each>& mine, const std::vector<Each>& theirs,
                            const std::set<std::string>& usedByMe = {}, const std::set<std::string>& usedByThem = {}) {
        const auto old = ById(base);
        const auto my = ById(mine);
        const auto their = ById(theirs);
        std::vector<Each> out;
        for (const auto& each : theirs) {
            const std::string id = kind_.id(each);
            const auto* before = Find(old, id);
            if (const auto* own = Find(my, id)) {
                AddBoth(out, before, *own, each);
            } else if (!before) {
                out.push_back(each);
            } else if (const bool isUsed = usedByThem.contains(id); isUsed || !kind_.isSame(*before, each)) {
                if (choices_.TakesTheirs({id, kind_.name(each), "all", kDeleted, isUsed ? "in use" : kChanged})) {
                    out.push_back(each);
                }
            }
        }
        for (const auto& each : mine) {
            const std::string id = kind_.id(each);
            if (Find(their, id)) {
                continue;
            }
            const auto* before = Find(old, id);
            const bool isUsed = usedByMe.contains(id);
            const bool isGone = before && ((!isUsed && kind_.isSame(*before, each)) || choices_.TakesTheirs({id, kind_.name(each), "all", isUsed ? "in use" : kChanged, kDeleted}));
            if (!isGone) {
                out.push_back(each);
            }
        }
        return out;
    }

private:
    using Map = std::map<std::string, const Each*>;
    Map ById(const std::vector<Each>& all) const {
        Map map;
        for (const auto& each : all) {
            map.emplace(kind_.id(each), &each);
        }
        return map;
    }
    static const Each* Find(const Map& map, const std::string& id) {
        const auto found = map.find(id);
        return found == map.end() ? nullptr : found->second;
    }
    void AddBoth(std::vector<Each>& out, const Each* base, const Each& mine, const Each& theirs) {
        const bool isMineNew = !base || !kind_.isSame(*base, mine);
        const bool isTheirsNew = !base || !kind_.isSame(*base, theirs);
        const bool isSame = kind_.isSame(mine, theirs);
        if (isSame || !isMineNew) {
            out.push_back(theirs);
        } else {
            out.push_back(isTheirsNew ? kind_.both(base, mine, theirs) : mine);
        }
    }

    Kind<Each> kind_;
    Choices& choices_;
};

template <class Each>
Kind<Each> Whole(std::string Each::* id, std::function<std::string(const Each&)> name, const char* what, Choices& choices) {
    return {[id](const Each& each) { return each.*id; }, name, [](const Each& a, const Each& b) { return a == b; },
            [id, name, what, &choices](const Each*, const Each& mine, const Each& theirs) {
                return choices.TakesTheirs({theirs.*id, name(theirs), what, kChanged, kChanged}) ? theirs : mine;
            }};
}

/// The walls with doors that are new or were changed since `base`, and the levels with such parts
std::set<std::string> UsedSince(const IfcDocument& base, const IfcDocument& now) {
    std::map<std::string_view, const IfcElement*> old;
    for (const auto& part : base.Elements()) {
        old.emplace(part.globalId, &part);
    }
    std::set<std::string> used;
    for (const auto& part : now.Elements()) {
        const auto before = old.find(part.globalId);
        if (!IsDetail(part) && (before == old.end() || !IsSamePart(*before->second, part))) {
            used.insert(part.hostGlobalId);
            used.insert(part.levelGlobalId);
            used.insert(part.familyTypeId);
        }
    }
    used.erase(std::string());
    return used;
}

/// The parts without the bars, bolts and bends, which SPARK3D makes
std::vector<IfcElement> OwnParts(const IfcDocument& building) {
    std::vector<IfcElement> parts;
    std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(parts), [](const auto& part) { return !IsDetail(part); });
    return parts;
}

/// A building has one terrain and one property line. When both people have made one, these are the same part.
void MatchSiteParts(std::vector<IfcElement>& mine, const std::vector<IfcElement>& theirs) {
    for (const char* kind : {kTerrain, kPropertyLine}) {
        const auto find = [&](auto& parts) { return std::find_if(parts.begin(), parts.end(), [&](const auto& part) { return IsSitePart(part) && part.properties.contains(kind); }); };
        const auto own = find(mine);
        const auto other = find(theirs);
        if (own != mine.end() && other != theirs.end()) {
            own->globalId = other->globalId;
        }
    }
}

void AddDetails(std::vector<IfcElement>& parts, const IfcDocument& mine, const IfcDocument& theirs) {
    using Key = std::tuple<std::string, std::string, std::map<std::string, std::string>>;
    std::set<Key> known;
    std::set<std::string> ids;
    for (const auto* from : {&theirs, &mine}) {
        std::vector<Key> added; // Several alike of one building all count.
        for (const auto& part : from->Elements()) {
            Key key{part.hostGlobalId, part.name, part.properties};
            if (IsDetail(part) && !known.contains(key) && ids.insert(part.globalId).second) {
                added.push_back(std::move(key));
                parts.push_back(part);
            }
        }
        known.insert(added.begin(), added.end());
    }
}

/// Puts things back that parts still need, and takes parts out whose wall is gone.
void Mend(IfcDocument& building, const IfcDocument& mine, const IfcDocument& theirs) {
    std::set<std::string> ids;
    for (const auto& part : building.Elements()) {
        ids.insert(part.globalId);
    }
    std::erase_if(building.EditElements(), [&](const auto& part) { return !part.hostGlobalId.empty() && !ids.contains(part.hostGlobalId); });
    std::set<std::string> levels;
    std::set<std::string> types;
    for (const auto& part : building.Elements()) {
        levels.insert(part.levelGlobalId);
        types.insert(part.familyTypeId);
    }
    for (const auto* from : {&theirs, &mine}) {
        for (const auto& level : from->Levels()) {
            if (levels.contains(level.globalId) && !building.FindLevel(level.globalId)) {
                building.AddLevel(level);
            }
        }
        for (const auto& type : from->FamilyTypes()) {
            if (types.contains(type.typeId) && !building.FindFamilyType(type.typeId)) {
                building.AddFamilyType(type);
            }
        }
    }
}

/// How many things of one kind differ between two buildings
template <class Each, class Id, class Same>
int Differences(const std::vector<Each>& a, const std::vector<Each>& b, const Id& id, const Same& isSame) {
    std::map<std::string, const Each*> rest;
    for (const auto& each : a) {
        rest.emplace(id(each), &each);
    }
    int count = 0;
    for (const auto& each : b) {
        const auto found = rest.find(id(each));
        if (found == rest.end()) {
            ++count;
            continue;
        }
        count += isSame(*found->second, each) ? 0 : 1;
        rest.erase(found);
    }
    return count + static_cast<int>(rest.size());
}

int Differences(const IfcDocument& a, const IfcDocument& b) {
    const auto equal = [](const auto& p, const auto& q) { return p == q; };
    auto parts = OwnParts(a);
    const auto others = OwnParts(b);
    MatchSiteParts(parts, others);
    return Differences(a.Levels(), b.Levels(), [](const auto& each) { return each.globalId; }, equal) +
           Differences(a.GridLines(), b.GridLines(), [](const auto& each) { return each.label; }, IsSameAxis) +
           Differences(a.FamilyTypes(), b.FamilyTypes(), [](const auto& each) { return each.typeId; }, equal) +
           Differences(a.Systems(), b.Systems(), [](const auto& each) { return each.id; }, equal) +
           Differences(parts, others, [](const auto& each) { return each.globalId; }, IsSamePart);
}

/// A value that a building has once
template <class Value>
Value OneOf(const Value& base, const Value& mine, const Value& theirs, const char* what, Choices& choices) {
    const bool isMine = mine != base && mine != theirs && (theirs == base || !choices.TakesTheirs({what, what, what, kChanged, kChanged}));
    return isMine ? mine : theirs;
}

void MergeLists(IfcDocument& building, const IfcDocument& base, const IfcDocument& mine, const IfcDocument& theirs, Choices& choices) {
    const auto usedByMe = UsedSince(base, mine);
    const auto usedByThem = UsedSince(base, theirs);
    for (const auto& level : ListMerger<IfcLevel>(Whole<IfcLevel>(&IfcLevel::globalId, [](const auto& each) { return each.name; }, "level", choices), choices)
                                 .Merge(base.Levels(), mine.Levels(), theirs.Levels(), usedByMe, usedByThem)) {
        building.AddLevel(level);
    }
    auto grids = Whole<IfcGridLine>(&IfcGridLine::label, [](const auto& each) { return each.label; }, "axis", choices);
    grids.isSame = IsSameAxis;
    for (const auto& grid : ListMerger<IfcGridLine>(grids, choices).Merge(base.GridLines(), mine.GridLines(), theirs.GridLines())) {
        building.AddGridLine(grid);
    }
    for (const auto& type : ListMerger<IfcFamilyType>(Whole<IfcFamilyType>(&IfcFamilyType::typeId, [](const auto& each) { return each.typeName; }, "type", choices), choices)
                                .Merge(base.FamilyTypes(), mine.FamilyTypes(), theirs.FamilyTypes(), usedByMe, usedByThem)) {
        building.AddFamilyType(type);
    }
    building.EditSystems() = ListMerger<BuildingSystem>(Whole<BuildingSystem>(&BuildingSystem::id, [](const auto& each) { return each.name; }, "group", choices), choices)
                                 .Merge(base.Systems(), mine.Systems(), theirs.Systems());
    Kind<IfcElement> parts{[](const auto& each) { return each.globalId; }, [](const auto& each) { return each.name; }, IsSamePart,
                           [&](const IfcElement* before, const IfcElement& own, const IfcElement& other) {
                               if (IsSitePart(own) && IsSitePart(other)) { // Its numbers only fit together.
                                   return choices.TakesTheirs({other.globalId, other.name, "place or size", kChanged, kChanged}) ? other : own;
                               }
                               const IfcElement none;
                               return PartMerger(before ? *before : none, own, other, choices).Merge();
                           }};
    auto own = OwnParts(mine);
    const auto others = OwnParts(theirs);
    MatchSiteParts(own, others);
    building.EditElements() = ListMerger<IfcElement>(std::move(parts), choices).Merge(OwnParts(base), own, others, usedByMe, usedByThem);
}

} // namespace

bool IsSamePart(const IfcElement& a, const IfcElement& b) {
    return a.name == b.name && a.type == b.type && a.discipline == b.discipline && a.levelGlobalId == b.levelGlobalId && a.hostGlobalId == b.hostGlobalId &&
           a.materialName == b.materialName && a.familyTypeId == b.familyTypeId && a.phase == b.phase && a.color == b.color && a.ifcClass == b.ifcClass &&
           a.properties == b.properties && SystemsOf(a) == SystemsOf(b) && IsSamePlace(a, b);
}

MergedBuilding MergeBuildings(const IfcDocument& base, const IfcDocument& mine, const IfcDocument& theirs, const std::set<std::string>& takeTheirs) {
    MergedBuilding out;
    Choices choices(takeTheirs, out.conflicts);
    auto& building = out.building;
    building.SetProjectName(OneOf(base.ProjectName(), mine.ProjectName(), theirs.ProjectName(), "project name", choices));
    building.SetSite(OneOf(base.Site(), mine.Site(), theirs.Site(), "location", choices));
    MergeLists(building, base, mine, theirs, choices);
    AddDetails(building.EditElements(), mine, theirs);
    building.EditHomes() = theirs.Homes();
    for (const auto& [kind, homes] : mine.Homes()) {
        building.EditHomes()[kind].insert(homes.begin(), homes.end());
    }
    building.EditMaterialCategories() = theirs.MaterialCategories();
    building.EditMaterialCategories().insert(mine.MaterialCategories().begin(), mine.MaterialCategories().end());
    Mend(building, mine, theirs);
    // Counted at the end: after a decision for one side, nothing of the other one is taken.
    out.received = Differences(mine, building);
    out.sent = Differences(theirs, building);
    UpdateShapes(building);
    return out;
}

} // namespace spark3d::bim
