#include "spark3d/bim/part_form.hpp"

#include "outline.hpp"
#include "part_shape.hpp"
#include "room_outline.hpp"
#include "special_shapes.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_details.hpp"
#include "wall_joints.hpp"
#include "wall_tops.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kGap = 1e-6;

bool IsRun(IfcElementType type) {
    switch (type) {
    case IfcElementType::Wall:
    case IfcElementType::Beam:
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
    case IfcElementType::Door:
    case IfcElementType::Window:
        return true;
    default:
        return false;
    }
}

bool IsArea(IfcElementType type) {
    switch (type) {
    case IfcElementType::Slab:
    case IfcElementType::Roof:
    case IfcElementType::Ceiling:
    case IfcElementType::Space:
    case IfcElementType::Column:
    case IfcElementType::Footing:
        return true;
    default:
        return false;
    }
}

bool IsFilling(const IfcElement& element) {
    return element.type == IfcElementType::Door || element.type == IfcElementType::Window;
}

std::vector<Vec3> RectangleOf(const Aabb3& box) {
    return {{box.min.x, box.min.y, box.min.z}, {box.max.x, box.min.y, box.min.z}, {box.max.x, box.max.y, box.min.z}, {box.min.x, box.max.y, box.min.z}};
}

/// The run through a rectangle that is longer than wide. Its corners are counterclockwise.
PartForm RunThrough(const std::vector<Vec3>& corners, double bottom, double height, IfcElementType type) {
    const auto side = [&](std::size_t i) { return std::hypot(corners[(i + 1) % 4].x - corners[i].x, corners[(i + 1) % 4].y - corners[i].y); };
    const std::size_t first = side(0) >= side(1) ? 0 : 1;
    const auto middle = [&](std::size_t i) {
        const Vec3& a = corners[i % 4];
        const Vec3& b = corners[(i + 1) % 4];
        return Vec3{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5, StandsOnLine(type) ? bottom : bottom + height * 0.5};
    };
    Vec3 start = middle(first + 3);
    Vec3 end = middle(first + 1);
    // From the left or from below, as people measure
    if (end.x < start.x - kGap || (std::abs(end.x - start.x) <= kGap && end.y < start.y)) {
        std::swap(start, end);
    }
    return RunForm(start, end, side(first + 1), height);
}

std::optional<PartForm> FormOfBox(const IfcElement& element) {
    const Aabb3& box = element.bounds;
    if (IsArea(element.type)) {
        return AreaForm({RectangleOf(box)}, box.SizeZ());
    }
    if (!IsRun(element.type)) {
        return std::nullopt;
    }
    const bool isTube = element.type == IfcElementType::Duct || element.type == IfcElementType::Pipe;
    if (isTube && box.SizeZ() > std::max(box.SizeX(), box.SizeY())) {
        const Vec3 middle = box.Center();
        const double past = box.SizeY() * 0.5;
        return RunForm({middle.x, middle.y, box.min.z + past}, {middle.x, middle.y, box.max.z - past}, box.SizeY(), box.SizeX());
    }
    auto form = RunThrough(RectangleOf(box), box.min.z, box.SizeZ(), element.type);
    if (isTube) {
        const auto line = PlanLineOf(form);
        const double past = form.width * 0.5;
        if (!line || line->length < form.width + 0.01) {
            return std::nullopt;
        }
        const Point2 a = line->At(past, 0.0);
        const Point2 b = line->At(line->length - past, 0.0);
        form.line = {{a.x, a.y, form.line[0].z}, {b.x, b.y, form.line[1].z}};
    }
    return form;
}

/// Reads the outline of a shape that goes straight up
std::optional<PartForm> FormOfShape(const IfcElement& element) {
    const Aabb3& box = element.bounds;
    const auto loops = SectionOf(ShapeOf(element), 2, box.Center().z);
    if (loops.empty() || std::abs(AreaOf(loops) * box.SizeZ() - SolidVolume(element)) > 1e-4 * SolidVolume(element)) {
        return std::nullopt;
    }
    for (const auto& p : element.shape->points) {
        if (p.z > 1e-6 && p.z < 1.0 - 1e-6) {
            return std::nullopt;
        }
    }
    std::vector<std::vector<Vec3>> outline;
    for (const bool isHole : {false, true}) {
        for (const auto& loop : loops) {
            if ((AreaOf(loop) < 0.0) != isHole) {
                continue;
            }
            auto& out = outline.emplace_back();
            for (const auto& p : loop) {
                out.push_back({p.x, p.y, box.min.z});
            }
        }
    }
    if (outline.size() > 1 && AreaOf(loops[1]) > 0.0) {
        return std::nullopt; // Several pieces
    }
    if (IsArea(element.type)) {
        return AreaForm(std::move(outline), box.SizeZ());
    }
    if (!IsRun(element.type) || outline.size() != 1 || outline.front().size() != 4) {
        return std::nullopt;
    }
    const auto& c = outline.front();
    const double long1 = std::hypot(c[2].x - c[0].x, c[2].y - c[0].y);
    const double long2 = std::hypot(c[3].x - c[1].x, c[3].y - c[1].y);
    const bool isRectangle = std::abs(long1 - long2) < 1e-4 && std::abs(c[0].x + c[2].x - c[1].x - c[3].x) < 1e-4 && std::abs(c[0].y + c[2].y - c[1].y - c[3].y) < 1e-4;
    if (!isRectangle || element.type == IfcElementType::Duct || element.type == IfcElementType::Pipe) {
        return std::nullopt;
    }
    return RunThrough(c, box.min.z, box.SizeZ(), element.type);
}

void ForEachPoint(PartForm& form, const std::function<void(Vec3&)>& change) {
    std::for_each(form.line.begin(), form.line.end(), change);
    for (auto* loops : {&form.outline, &form.footprint}) {
        for (auto& loop : *loops) {
            std::for_each(loop.begin(), loop.end(), change);
        }
    }
}

/// Runs the points of every loop the other way, which mirroring turns around
void TurnLoops(PartForm& form) {
    if (!form.slopes.empty()) {
        std::reverse(form.slopes.begin(), form.slopes.end() - 1); // The last side stays between the same two points.
    }
    for (auto* loops : {&form.outline, &form.footprint}) {
        for (auto& loop : *loops) {
            std::reverse(loop.begin(), loop.end());
        }
    }
}

bool Crosses(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    const auto turn = [](const Vec3& p, const Vec3& q, const Vec3& r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    return turn(a, b, c) * turn(a, b, d) < 0.0 && turn(c, d, a) * turn(c, d, b) < 0.0;
}

bool IsInside(const Vec3& p, const std::vector<Vec3>& loop) {
    bool inside = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        if ((loop[i].y > p.y) != (loop[j].y > p.y) && p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) {
            inside = !inside;
        }
    }
    return inside;
}

double SizeOf(const std::vector<Vec3>& loop) {
    Loop flat;
    for (const auto& p : loop) {
        flat.push_back({p.x, p.y});
    }
    return std::abs(AreaOf(flat));
}

} // namespace

PartForm RunForm(const Vec3& start, const Vec3& end, double width, double height) {
    PartForm form;
    form.line = {start, end};
    form.width = width;
    form.height = height;
    return form;
}

PartForm AreaForm(std::vector<std::vector<Vec3>> outline, double height) {
    PartForm form;
    form.outline = std::move(outline);
    form.height = height;
    return form;
}

void SetForm(IfcElement& element, PartForm form) {
    form.footprint = form.line.empty() ? form.outline : std::vector<std::vector<Vec3>>{StraightFootprint(element.type, form)};
    element.form = std::move(form);
    ApplyForm(element, {});
}

std::optional<PartForm> FormOf(const IfcElement& element) {
    if (element.form) {
        return element.form;
    }
    if (element.bounds.Volume() <= 0.0) {
        return std::nullopt;
    }
    if (IsPlainBox(element)) {
        return FormOfBox(element);
    }
    return element.shape ? FormOfShape(element) : std::nullopt;
}

void FitForm(IfcElement& element) {
    if (!element.form) {
        return;
    }
    PartForm& form = *element.form;
    const Aabb3 from = std::exchange(form.box, element.bounds);
    const Aabb3& to = element.bounds;
    const auto scale = [](double now, double before) { return before > 0.0 && std::abs(now - before) > 1e-9 ? now / before : 1.0; };
    const Vec3 by{scale(to.SizeX(), from.SizeX()), scale(to.SizeY(), from.SizeY()), scale(to.SizeZ(), from.SizeZ())};
    const Vec3 move{to.min.x - from.min.x, to.min.y - from.min.y, to.min.z - from.min.z};
    const bool isStretched = by.x != 1.0 || by.y != 1.0 || by.z != 1.0;
    if (!isStretched && std::abs(move.x) < 1e-9 && std::abs(move.y) < 1e-9 && std::abs(move.z) < 1e-9) {
        return;
    }
    if (const auto line = isStretched ? PlanLineOf(form) : std::nullopt) {
        form.width *= std::abs(line->way.y) < kGap ? by.y : std::abs(line->way.x) < kGap ? by.x : 1.0;
    }
    form.height *= by.z;
    ForEachPoint(form, [&](Vec3& p) { p = {to.min.x + (p.x - from.min.x) * by.x, to.min.y + (p.y - from.min.y) * by.y, to.min.z + (p.z - from.min.z) * by.z}; });
}

void MirrorForm(IfcElement& element, bool frontToBack) {
    if (!element.form) {
        return;
    }
    PartForm& form = *element.form;
    ForEachPoint(form, [&](Vec3& p) {
        if (frontToBack) {
            p.y = form.box.min.y + form.box.max.y - p.y;
        } else {
            p.x = form.box.min.x + form.box.max.x - p.x;
        }
    });
    TurnLoops(form);
    for (auto& loop : form.section.edges) {
        std::for_each(loop.begin(), loop.end(), [](Vec3& p) { p.x = -p.x; });
        std::reverse(loop.begin(), loop.end());
    }
    form.turn = -form.turn;
}

namespace {

/// Makes the shapes of parts that are all there at the same time.
void UpdateTogether(std::vector<IfcElement>& elements) {
    std::unordered_map<std::string, std::size_t> walls;
    for (std::size_t i = 0; i < elements.size(); ++i) {
        if (elements[i].type == IfcElementType::Wall && elements[i].form) {
            walls.emplace(elements[i].globalId, i);
        }
    }
    FollowStairs(elements);
    std::vector<WallCuts> cuts(elements.size());
    for (const auto& each : elements) {
        const auto host = IsFilling(each) ? walls.find(each.hostGlobalId) : walls.end();
        if (host == walls.end()) {
            continue;
        }
        if (const auto place = PlaceIn(elements[host->second], each)) {
            const double bottom = BottomOf(IfcElementType::Wall, *elements[host->second].form) + place->sill;
            cuts[host->second].holes.push_back({place->offset, place->offset + place->width, bottom, bottom + place->height});
        }
    }
    auto joined = JoinWalls(elements);
    for (std::size_t i = 0; i < elements.size(); ++i) {
        auto& each = elements[i];
        if (!each.form) {
            continue;
        }
        if (!joined[i].empty()) {
            each.form->footprint = {std::move(joined[i])};
        } else {
            each.form->footprint = each.form->line.empty() ? each.form->outline : std::vector<std::vector<Vec3>>{StraightFootprint(each.type, *each.form)};
        }
        ApplyForm(each, cuts[i]);
    }
    // Under their roofs, which have their shape now
    for (const auto& [index, top] : TopsUnderRoofs(elements)) {
        cuts[index].top = top;
        ApplyForm(elements[index], cuts[index]);
    }
    UpdateRooms(elements);
}

} // namespace

void UpdateShapes(IfcDocument& building) {
    auto& elements = building.EditElements();
    const auto options = DesignOptionsOf(building);
    if (options.empty()) {
        UpdateTogether(elements);
        UpdateDetails(building);
        return;
    }
    std::vector<std::string> optionOf;
    optionOf.reserve(elements.size());
    for (const auto& part : elements) {
        optionOf.push_back(OptionOf(building, part));
    }
    // Each option for itself with the main ones of the other sets, and at last the main ones, so that these count for the parts
    // that are always there
    const auto update = [&](const DesignOption* shown) {
        std::set<std::string_view> all{""};
        for (const auto& option : options) {
            if (shown && option.set == shown->set ? option.id == shown->id : option.isMain) {
                all.insert(option.id);
            }
        }
        std::vector<IfcElement> parts;
        std::vector<std::size_t> places;
        for (std::size_t i = 0; i < elements.size(); ++i) {
            if (all.contains(optionOf[i])) {
                parts.push_back(elements[i]);
                places.push_back(i);
            }
        }
        UpdateTogether(parts);
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (!shown || optionOf[places[i]] == shown->id) {
                elements[places[i]] = std::move(parts[i]);
            }
        }
    };
    for (const auto& option : options) {
        if (!option.isMain) {
            update(&option);
        }
    }
    update(nullptr);
    UpdateDetails(building);
}

Result<bool> ChangeForm(IfcDocument& building, std::string_view id, PartForm form) {
    using Answer = Result<bool>;
    const auto old = building.FindElement(id);
    if (!old) {
        return Answer::Failure("This part is no longer in the building.");
    }
    if (const std::string problem = ProblemOfSpecial(old->type, form); !problem.empty()) {
        return Answer::Failure(problem);
    }
    if (form.line.size() == 2) {
        const Vec3 way{form.line[1].x - form.line[0].x, form.line[1].y - form.line[0].y, form.line[1].z - form.line[0].z};
        if (std::hypot(way.x, way.y, way.z) < 0.05 || (form.width <= 0.0 && old->type != IfcElementType::Railing)) {
            return Answer::Failure("The part has to be longer than 50 mm and thicker than 0.");
        }
    } else if (const std::string problem = form.line.empty() ? ProblemOf(form.outline) : ""; !problem.empty()) {
        return Answer::Failure(problem);
    }
    if (form.height <= 0.0) {
        return Answer::Failure("The height has to be more than 0.");
    }
    IfcElement part = *old;
    SetForm(part, std::move(form));
    std::vector<IfcElement> openings;
    for (const auto& each : building.Elements()) {
        if (part.type != IfcElementType::Wall || each.hostGlobalId != id || !IsFilling(each)) {
            continue;
        }
        const auto place = PlaceIn(*old, each);
        openings.push_back(each);
        if (!place) {
            continue;
        }
        if (const auto put = PutInto(part, openings.back(), *place); !put) {
            return Answer::Failure(each.name + ": " + put.error);
        }
    }
    building.UpdateElement(part);
    for (const auto& each : openings) {
        building.UpdateElement(each);
    }
    return Answer::Success(true);
}

std::string ProblemOfForm(IfcElementType type, const PartForm& form) {
    if (form.line.empty() == form.outline.empty()) {
        return "A part has a line or an outline, and not both.";
    }
    if (const std::string problem = ProblemOfSpecial(type, form); !problem.empty()) {
        return problem;
    }
    const bool hasLine = !form.line.empty();
    if (hasLine ? IsArea(type) : IsRun(type)) {
        return hasLine ? "This kind of part needs an outline." : "This kind of part needs a line.";
    }
    const bool canTurn = type == IfcElementType::Stair || type == IfcElementType::Ramp || type == IfcElementType::Railing || type == IfcElementType::Rebar;
    if (hasLine && !canTurn && form.line.size() != 2) {
        return "The line of this part goes from one point to another.";
    }
    return hasLine ? std::string() : ProblemOf(form.outline);
}

std::optional<OpeningPlace> PlaceIn(const IfcElement& wall, const IfcElement& opening) {
    const auto host = FormOf(wall);
    const auto form = FormOf(opening);
    const auto line = host ? PlanLineOf(*host) : std::nullopt;
    if (!line || !form || form->line.size() != 2) {
        return std::nullopt;
    }
    const double a = line->Along({form->line[0].x, form->line[0].y});
    const double b = line->Along({form->line[1].x, form->line[1].y});
    return OpeningPlace{std::min(a, b), form->line[0].z - host->line[0].z, std::abs(b - a), form->height};
}

Result<bool> PutInto(const IfcElement& wall, IfcElement& opening, const OpeningPlace& place) {
    using Answer = Result<bool>;
    const auto host = FormOf(wall);
    const auto line = host ? PlanLineOf(*host) : std::nullopt;
    if (!line) {
        return Answer::Failure("Doors and windows need a straight wall.");
    }
    if (place.width <= 0.05 || place.height <= 0.05 || place.offset < -kGap || place.sill < -kGap) {
        return Answer::Failure("Invalid opening dimensions or offset.");
    }
    if (place.offset + place.width > line->length + kGap) {
        return Answer::Failure("Opening exceeds host wall length.");
    }
    // A wall under a roof can go higher than its own height.
    if (place.sill + place.height > std::max(host->height, wall.bounds.max.z - host->line[0].z) + kGap) {
        return Answer::Failure("Opening exceeds host wall height.");
    }
    const Point2 a = line->At(place.offset, 0.0);
    const Point2 b = line->At(place.offset + place.width, 0.0);
    const double z = host->line[0].z + place.sill;
    SetForm(opening, RunForm({a.x, a.y, z}, {b.x, b.y, z}, host->width, place.height));
    return Answer::Success(true);
}

std::string ProblemOf(const std::vector<std::vector<Vec3>>& outline) {
    constexpr std::size_t kMostPoints = 2000;
    std::vector<std::pair<Vec3, Vec3>> sides;
    if (outline.empty()) {
        return "The outline is empty.";
    }
    for (std::size_t loop = 0; loop < outline.size(); ++loop) {
        const auto& points = outline[loop];
        if (points.size() < 3 || SizeOf(points) < 1e-4) {
            return "An outline needs at least three points around an area.";
        }
        if (loop > 0 && !IsInside(points.front(), outline.front())) {
            return "A hole lies outside of the outline.";
        }
        for (std::size_t i = 0; i < points.size(); ++i) {
            sides.emplace_back(points[i], points[(i + 1) % points.size()]);
        }
    }
    if (sides.size() > kMostPoints) {
        return "The outline has too many points.";
    }
    for (std::size_t i = 0; i < sides.size(); ++i) {
        for (std::size_t j = i + 1; j < sides.size(); ++j) {
            if (Crosses(sides[i].first, sides[i].second, sides[j].first, sides[j].second)) {
                return "The outline crosses itself.";
            }
        }
    }
    return {};
}

std::vector<std::vector<Vec3>> OutlinesFrom(const std::vector<FlatLine>& lines) {
    constexpr double kTouch = 0.001;
    const auto near = [](const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y) <= kTouch; };
    std::vector<bool> used(lines.size(), false);
    std::vector<std::vector<Vec3>> out;
    for (std::size_t first = 0; first < lines.size(); ++first) {
        if (used[first] || near(lines[first].from, lines[first].to)) {
            continue;
        }
        used[first] = true;
        std::vector<Vec3> loop{lines[first].from};
        Vec3 end = lines[first].to;
        for (bool found = true; found && !near(end, loop.front());) {
            found = false;
            for (std::size_t i = 0; i < lines.size() && !found; ++i) {
                const bool fromHere = near(lines[i].from, end);
                if (!used[i] && (fromHere || near(lines[i].to, end))) {
                    used[i] = found = true;
                    loop.push_back(end);
                    end = fromHere ? lines[i].to : lines[i].from;
                }
            }
        }
        if (near(end, loop.front()) && loop.size() >= 3) {
            out.push_back(std::move(loop));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return SizeOf(a) > SizeOf(b); });
    return out;
}

} // namespace spark3d::bim
