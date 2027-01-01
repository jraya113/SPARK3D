#include "spark3d/bim/stairs.hpp"

#include "part_shape.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "special_shapes.hpp"
#include "wall_tops.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

using Made = Result<std::string>;

void AddCorner(std::vector<Vec3>& line, const Point2& p, double z) {
    if (line.empty() || std::hypot(line.back().x - p.x, line.back().y - p.y) > 0.05) {
        line.push_back({p.x, p.y, z});
    }
}

PlanLine LineOf(const Climb::Flight& flight) {
    PartForm part;
    part.line = {flight.start, flight.end};
    return *PlanLineOf(part);
}

/// The corner of the railing on a landing, where the edges of two flights meet. Nothing when they are parallel.
std::optional<Point2> Meeting(const PlanLine& a, const PlanLine& b, double side) {
    const double turn = a.way.x * b.way.y - a.way.y * b.way.x;
    if (std::abs(turn) < 1e-6) {
        return std::nullopt;
    }
    const Point2 p = a.At(0.0, side);
    const Point2 q = b.At(0.0, side);
    const double along = ((q.x - p.x) * b.way.y - (q.y - p.y) * b.way.x) / turn;
    return a.At(along, side);
}

} // namespace

PartForm StairForm(const StairWish& wish, double height) {
    const double angle = wish.degrees * std::numbers::pi / 180.0;
    Point2 way{std::cos(angle), std::sin(angle)};
    PartForm form;
    form.width = wish.width;
    form.height = height;
    form.frame = wish.slab;
    form.steps = wish.steps;
    form.line = {wish.start};
    const auto go = [&](double by) {
        const Vec3& last = form.line.back();
        form.line.push_back({last.x + way.x * by, last.y + way.y * by, last.z});
    };
    const auto turn = [&] { way = wish.turnsLeft ? Point2{-way.y, way.x} : Point2{way.y, -way.x}; };
    if (wish.plan == StairPlan::Straight) {
        go(wish.tread * wish.steps);
        return form;
    }
    const int first = (wish.steps + 1) / 2; // The last one of these is the landing.
    go(wish.tread * (first - 1) + wish.width * 0.5);
    turn();
    if (wish.plan == StairPlan::Half) {
        go(wish.width + wish.gap);
        turn();
    }
    go(wish.width * 0.5 + wish.tread * (wish.steps - first));
    return form;
}

void SetClimbWidth(PartForm& form, double width) {
    const double more = width - form.width;
    form.width = width;
    const auto old = form.line;
    if (old.size() < 3) {
        return; // Without a landing only the width changes.
    }
    Vec3 moved{};
    for (std::size_t i = 1; i < old.size(); ++i) {
        const double dx = old[i].x - old[i - 1].x;
        const double dy = old[i].y - old[i - 1].y;
        const double length = std::hypot(dx, dy);
        if (length > 1e-9) { // Half a landing at an end of the line, one at each end between two landings
            const double by = (i == 1 || i + 1 == old.size() ? 0.5 : 1.0) * more / length;
            moved.x += dx * by;
            moved.y += dy * by;
        }
        form.line[i].x += moved.x;
        form.line[i].y += moved.y;
    }
}

int StepsFor(double height, double highest) {
    return std::max(2, static_cast<int>(std::ceil(height / highest - 1e-6)));
}

std::optional<StairSizes> StairSizesOf(const IfcElement& stair) {
    const bool hasSteps = stair.type == IfcElementType::Stair;
    if (!stair.form || (!hasSteps && stair.type != IfcElementType::Ramp)) {
        return std::nullopt;
    }
    const Climb climb = ClimbOf(*stair.form, hasSteps);
    if (climb.flights.empty()) {
        return std::nullopt;
    }
    StairSizes out;
    out.width = stair.form->width;
    out.riser = hasSteps ? stair.form->height / stair.form->steps : 0.0;
    out.flights = static_cast<int>(climb.flights.size());
    for (std::size_t i = 0; i < climb.landings.size(); ++i) { // The pieces of one landing count once.
        out.landings += i == 0 || climb.landings[i].after != climb.landings[i - 1].after ? 1 : 0;
    }
    for (const auto& flight : climb.flights) {
        const double length = LineOf(flight).length;
        const int treads = flight.isLast ? flight.steps : flight.steps - 1;
        if (treads > 0) {
            out.tread = out.tread > 0.0 ? std::min(out.tread, length / treads) : length / treads;
        }
        out.slope = std::max(out.slope, (flight.end.z - flight.start.z) / length);
    }
    return out;
}

std::vector<Vec3> RailingLine(const PartForm& climb, bool left, double inset) {
    const bool hasSteps = climb.steps > 0;
    const Climb parts = ClimbOf(climb, hasSteps);
    const double side = (climb.width * 0.5 - inset) * (left ? 1.0 : -1.0);
    // The pieces of the line between two flights lead around their landing.
    std::vector<PlanLine> lines;
    for (std::size_t i = 0; i + 1 < climb.line.size(); ++i) {
        PartForm part;
        part.line = {climb.line[i], climb.line[i + 1]};
        if (const auto line = PlanLineOf(part)) {
            lines.push_back(*line);
        }
    }
    std::vector<Vec3> out;
    std::size_t at = 0; // The piece that the last flight was on
    for (std::size_t i = 0; i < parts.flights.size(); ++i) {
        const auto& flight = parts.flights[i];
        const PlanLine line = LineOf(flight);
        const auto isOn = [&](const PlanLine& each) {
            const Point2 start{flight.start.x, flight.start.y};
            const double along = each.Along(start);
            return std::abs(each.Beside(start)) < 1e-6 && along > -1e-6 && along < each.length && each.way.x * line.way.x + each.way.y * line.way.y > 0.999;
        };
        std::size_t next = at;
        while (next + 1 < lines.size() && !isOn(lines[next])) {
            ++next;
        }
        for (std::size_t piece = at; i > 0 && piece < next; ++piece) {
            if (const auto corner = Meeting(lines[piece], lines[piece + 1], side)) {
                AddCorner(out, *corner, flight.start.z);
            }
        }
        at = next;
        AddCorner(out, line.At(0.0, side), flight.start.z);
        AddCorner(out, line.At(line.length, side), flight.end.z);
    }
    return out;
}

Result<std::string> AddStairs(IfcDocument& building, const std::string& id, const std::string& name, const std::string& baseLevel, const std::string& topLevel, const StairWish& wish,
                              const std::string& material) {
    const auto base = building.FindLevel(baseLevel);
    const auto top = building.FindLevel(topLevel);
    if (!base || !top) {
        return Made::Failure("The level of the stair is no longer in the building.");
    }
    if (top->elevationMeters <= base->elevationMeters) {
        return Made::Failure("The upper level has to be higher than the lower one.");
    }
    if (wish.steps < 2 || wish.width <= 0.0 || wish.tread <= 0.0) {
        return Made::Failure("A stair needs at least 2 steps, a width and a depth of its steps.");
    }
    StairWish placed = wish;
    placed.start.z = base->elevationMeters;
    IfcElement stair;
    stair.globalId = id;
    stair.name = name;
    stair.type = IfcElementType::Stair;
    stair.levelGlobalId = baseLevel;
    stair.materialName = material;
    stair.properties = {{"StepCount", std::to_string(wish.steps)}, {"TopLevel", topLevel}};
    PartForm form = StairForm(placed, top->elevationMeters - base->elevationMeters);
    if (const std::string problem = ProblemOfSpecial(stair.type, form); !problem.empty()) {
        return Made::Failure(problem);
    }
    SetForm(stair, std::move(form));
    building.AddElement(stair);
    return Made::Success(id);
}

Result<std::string> AddRamp(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<Vec3> line, double width, double rise, double slab,
                            const std::string& material) {
    const auto base = building.FindLevel(level);
    if (!base) {
        return Made::Failure("The level of the ramp is no longer in the building.");
    }
    IfcElement ramp;
    ramp.globalId = id;
    ramp.name = name;
    ramp.type = IfcElementType::Ramp;
    ramp.levelGlobalId = level;
    ramp.materialName = material;
    PartForm form;
    form.line = std::move(line);
    for (auto& p : form.line) {
        p.z = base->elevationMeters;
    }
    form.width = width;
    form.height = rise;
    form.frame = slab;
    if (const std::string problem = ProblemOfSpecial(ramp.type, form); !problem.empty()) {
        return Made::Failure(problem);
    }
    SetForm(ramp, std::move(form));
    building.AddElement(ramp);
    return Made::Success(id);
}

namespace {

IfcElement RailingOf(const std::string& id, const std::string& name, const std::string& level, const std::string& material) {
    IfcElement railing;
    railing.globalId = id;
    railing.name = name;
    railing.type = IfcElementType::Railing;
    railing.levelGlobalId = level;
    railing.materialName = material;
    return railing;
}

PartForm RailingForm(std::vector<Vec3> line, const RailingSizes& sizes) {
    PartForm form;
    form.line = std::move(line);
    form.width = sizes.post;
    form.height = sizes.height;
    form.frame = sizes.post;
    form.across = sizes.between;
    form.up = sizes.bars;
    return form;
}

} // namespace

Result<std::string> AddRailing(IfcDocument& building, const std::string& id, const std::string& name, const std::string& level, std::vector<Vec3> line, const RailingSizes& sizes,
                               const std::string& material) {
    const auto base = building.FindLevel(level);
    if (!base) {
        return Made::Failure("The level of the railing is no longer in the building.");
    }
    for (auto& p : line) {
        p.z += base->elevationMeters;
    }
    IfcElement railing = RailingOf(id, name, level, material);
    PartForm form = RailingForm(std::move(line), sizes);
    if (const std::string problem = ProblemOfSpecial(railing.type, form); !problem.empty()) {
        return Made::Failure(problem);
    }
    SetForm(railing, std::move(form));
    building.AddElement(railing);
    return Made::Success(id);
}

Result<std::vector<std::string>> AddRailingsTo(IfcDocument& building, const std::string& stair, const RailingSizes& sizes, const std::string& material) {
    using Answer = Result<std::vector<std::string>>;
    const auto part = building.FindElement(stair);
    const auto measured = part ? StairSizesOf(*part) : std::nullopt;
    if (!measured) {
        return Answer::Failure("Railings can go beside a stair or a ramp that was drawn in Spark Designer.");
    }
    std::vector<std::string> out;
    for (const bool left : {true, false}) {
        IfcElement railing = RailingOf(NewPartId(building, IfcElementType::Railing), NewPartName(building, IfcElementType::Railing), part->levelGlobalId, material);
        railing.hostGlobalId = stair;
        railing.properties[kStairSide] = left ? "Left" : "Right";
        PartForm form = RailingForm(RailingLine(*part->form, left, sizes.post * 0.5), sizes);
        form.height += measured->riser; // The height counts from the edges of the steps, and the line goes one step below them.
        if (const std::string problem = ProblemOfSpecial(railing.type, form); !problem.empty()) {
            return Answer::Failure(problem);
        }
        SetForm(railing, std::move(form));
        building.AddElement(railing);
        out.push_back(railing.globalId);
    }
    return Answer::Success(std::move(out));
}

} // namespace spark3d::bim
