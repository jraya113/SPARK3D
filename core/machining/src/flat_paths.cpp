#include "spark3d/machining/flat_cut.hpp"

#include "router_heights.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::machining {

namespace {

using kernel::FlatOutline;
using kernel::PathLoop;
using kernel::PathPiece;
using kernel::Vec2;

constexpr double kSafe = 5.0; // Above the sheet
constexpr double kFar = std::numeric_limits<double>::infinity();

double DistanceTo(const PathPiece& piece, const Vec2& p) {
    if (piece.turn == 0.0) {
        const double du = piece.to.u - piece.from.u;
        const double dv = piece.to.v - piece.from.v;
        const double squared = du * du + dv * dv;
        const double part = squared > 0.0 ? std::clamp(((p.u - piece.from.u) * du + (p.v - piece.from.v) * dv) / squared, 0.0, 1.0) : 0.0;
        return std::hypot(p.u - piece.from.u - du * part, p.v - piece.from.v - dv * part);
    }
    const double radius = std::hypot(piece.from.u - piece.center.u, piece.from.v - piece.center.v);
    double angle = std::atan2(p.v - piece.center.v, p.u - piece.center.u) -
                   std::atan2(piece.from.v - piece.center.v, piece.from.u - piece.center.u);
    constexpr double kTurn = 2.0 * std::numbers::pi;
    angle = piece.turn > 0.0 ? angle - std::floor(angle / kTurn) * kTurn : angle - std::ceil(angle / kTurn) * kTurn;
    if (std::abs(angle) <= std::abs(piece.turn)) {
        return std::abs(std::hypot(p.u - piece.center.u, p.v - piece.center.v) - radius);
    }
    return std::min(std::hypot(p.u - piece.from.u, p.v - piece.from.v), std::hypot(p.u - piece.to.u, p.v - piece.to.v));
}

/// How far the place is from all outlines
double DistanceTo(const std::vector<FlatOutline>& parts, const Vec2& p, double enough) {
    double least = kFar;
    for (const auto& part : parts) {
        const auto extent = ExtentOf(part.border);
        const double away = std::hypot(std::max({extent.min.u - p.u, p.u - extent.max.u, 0.0}),
                                       std::max({extent.min.v - p.v, p.v - extent.max.v, 0.0}));
        if (away > enough) {
            continue;
        }
        for (const auto& piece : part.border) {
            least = std::min(least, DistanceTo(piece, p));
        }
        for (const auto& hole : part.holes) {
            for (const auto& piece : hole) {
                least = std::min(least, DistanceTo(piece, p));
            }
        }
    }
    return least;
}

/// The loop from this place on
PathLoop StartingAt(const PathLoop& loop, std::size_t piece, double part) {
    const Vec2 start = loop[piece].At(part);
    PathPiece first = loop[piece];
    PathPiece last = loop[piece];
    first.from = start;
    first.turn *= 1.0 - part;
    last.to = start;
    last.turn *= part;
    PathLoop out{first};
    for (std::size_t i = 1; i < loop.size(); ++i) {
        out.push_back(loop[(piece + i) % loop.size()]);
    }
    if (part > 0.0) {
        out.push_back(last);
    }
    return out;
}

/// To the left of the way at the start of a piece
Vec2 LeftOf(const PathPiece& piece) {
    double du = piece.to.u - piece.from.u;
    double dv = piece.to.v - piece.from.v;
    if (piece.turn != 0.0) {
        const double side = piece.turn > 0.0 ? 1.0 : -1.0;
        du = -(piece.from.v - piece.center.v) * side;
        dv = (piece.from.u - piece.center.u) * side;
    }
    const double length = std::hypot(du, dv);
    return length > 0.0 ? Vec2{-dv / length, du / length} : Vec2{0.0, 1.0};
}

class FlatPlanner {
public:
    FlatPlanner(const std::vector<FlatOutline>& parts, const FlatProcess& process, const Machine& machine, const Sheet& sheet)
        : parts_(parts), process_(process), kind_(machine.kind), sheet_(sheet), width_(process.Width(machine.kind)) {}

    FlatPaths Run();

private:
    void CutLoop(const PathLoop& outline, bool isHole);
    void CutWithBeam(PathLoop loop);
    void CutWithTool(const PathLoop& loop, bool isHole);
    [[nodiscard]] std::vector<std::size_t> Order() const;
    struct Entry {
        PathLoop loop; // From its start on
        Vec2 pierce{};
    };
    [[nodiscard]] Entry EntryFor(const PathLoop& loop) const;
    void Fast(double x, double y, double z);
    void Go(const PathPiece& piece, double endZ, double feed, bool on);

    const std::vector<FlatOutline>& parts_;
    const FlatProcess& process_;
    MachineKind kind_;
    const Sheet& sheet_;
    double width_;
    kernel::Vec3 here_{};
    bool isPlaced_ = false;
    FlatPaths out_;
    std::set<std::string> notes_;
};

void FlatPlanner::Fast(double x, double y, double z) {
    if (!isPlaced_) {
        here_ = {x, y, kind_ == MachineKind::Laser ? 0.0 : kSafe};
        isPlaced_ = true;
    }
    Motion motion;
    motion.rapid = true;
    motion.from = here_;
    motion.to = {x, y, z};
    motion.on = kind_ == MachineKind::Mill;
    out_.motions.push_back(motion);
    here_ = motion.to;
}

void FlatPlanner::Go(const PathPiece& piece, double endZ, double feed, bool on) {
    Motion motion;
    motion.from = here_;
    motion.to = {piece.to.u, piece.to.v, endZ};
    motion.center = piece.center;
    motion.turn = piece.turn;
    motion.feed = feed;
    motion.on = on;
    out_.motions.push_back(motion);
    here_ = motion.to;
}

FlatPlanner::Entry FlatPlanner::EntryFor(const PathLoop& loop) const {
    std::vector<std::size_t> order(loop.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return loop[a].Length() > loop[b].Length(); });
    order.resize(std::min<std::size_t>(order.size(), 24));
    for (const double length : {process_.leadIn, process_.leadIn / 2.0, process_.leadIn / 4.0}) {
        if (length < 0.05) {
            break;
        }
        for (const auto i : order) {
            for (const double part : {0.5, 0.25, 0.75}) {
                auto turned = StartingAt(loop, i, part);
                const Vec2 start = turned.front().from;
                const Vec2 left = LeftOf(turned.front());
                bool isFree = true;
                for (int step = 1; step <= 8 && isFree; ++step) {
                    const double along = length * step / 8.0;
                    const Vec2 p{start.u + left.u * along, start.v + left.v * along};
                    isFree = p.u > 0.0 && p.v > 0.0 && p.u < sheet_.width && p.v < sheet_.depth &&
                             DistanceTo(parts_, p, width_) >= width_ / 2.0 + std::min(along, width_) * 0.5;
                }
                if (isFree) {
                    return {std::move(turned), {start.u + left.u * length, start.v + left.v * length}};
                }
            }
        }
    }
    return {loop, loop.front().from};
}

void FlatPlanner::CutWithBeam(PathLoop loop) {
    auto entry = EntryFor(loop);
    const auto& start = entry.loop.front().from;
    const bool hasLead = std::hypot(entry.pierce.u - start.u, entry.pierce.v - start.v) > 1.0e-6;
    if (!hasLead && process_.leadIn > 0.05) {
        notes_.insert("There is no room beside some outlines, so the beam starts right on them.");
    }
    const bool isPlasma = kind_ == MachineKind::Plasma;
    const double z = isPlasma ? process_.cutHeight : 0.0;
    Fast(entry.pierce.u, entry.pierce.v, isPlasma ? kSafe : 0.0);
    if (isPlasma) {
        Fast(entry.pierce.u, entry.pierce.v, process_.pierceHeight);
        Go({entry.pierce, entry.pierce, {}, 0.0}, z, process_.feed, true);
    }
    if (hasLead) {
        Go({entry.pierce, start, {}, 0.0}, z, process_.feed, true);
    }
    for (int pass = 0; pass < (isPlasma ? 1 : process_.passes); ++pass) {
        for (const auto& piece : entry.loop) {
            Go(piece, z, process_.feed, true);
        }
    }
    if (process_.leadOut > 0.0 && hasLead) {
        const Vec2 end = PathPiece{start, entry.pierce, {}, 0.0}.At(std::min(process_.leadOut / process_.leadIn, 1.0));
        Go({start, end, {}, 0.0}, z, process_.feed, true);
    }
    if (isPlasma) {
        Fast(here_.x, here_.y, kSafe);
    }
}

void FlatPlanner::CutWithTool(const PathLoop& loop, bool isHole) {
    // The longest piece first, so that the start does not lie in a corner
    const auto longest = std::max_element(loop.begin(), loop.end(), [](const auto& a, const auto& b) { return a.Length() < b.Length(); });
    const auto turned = StartingAt(loop, static_cast<std::size_t>(longest - loop.begin()), 0.5);
    const auto& start = turned.front().from;
    Fast(start.u, start.v, kSafe);
    Fast(start.u, start.v, 0.5);
    const RouterHeights heights(turned, process_, sheet_.thickness, isHole);
    for (const auto& step : heights.Steps()) {
        const double length = step.piece.Length();
        const double down = here_.z - step.z;
        const double steepness = down > 0.0 ? down / std::hypot(length, down) : 0.0;
        const double feed = steepness * process_.feed > process_.plunge ? process_.plunge / steepness : process_.feed;
        Go(step.piece, step.z, feed, true);
    }
    Fast(here_.x, here_.y, kSafe);
}

void FlatPlanner::CutLoop(const PathLoop& outline, bool isHole) {
    const auto lines = kernel::OffsetLoop(outline, (isHole ? -0.5 : 0.5) * width_);
    if (!lines || lines.value.empty()) {
        notes_.insert(isHole ? "Some holes are too small for this cut, and stay closed." : "The outline of a part cannot be cut.");
        return;
    }
    // Holes counter-clockwise and outlines clockwise, so that the part is on the right. There a torch cuts cleanest.
    for (const auto& line : lines.value) {
        PathLoop loop(line.rbegin(), line.rend());
        for (auto& piece : loop) {
            std::swap(piece.from, piece.to);
            piece.turn = -piece.turn;
        }
        if (kind_ == MachineKind::Mill) {
            CutWithTool(loop, isHole);
        } else {
            CutWithBeam(std::move(loop));
        }
    }
}

/// From the left to the right, but a part in a hole of another one comes before that one
std::vector<std::size_t> FlatPlanner::Order() const {
    std::vector<Extent> extents;
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        extents.push_back(ExtentOf(parts_[i].border));
        order.push_back(i);
    }
    const auto size = [&](std::size_t i) { return (extents[i].max.u - extents[i].min.u) * (extents[i].max.v - extents[i].min.v); };
    const auto isIn = [&](std::size_t a, std::size_t b) {
        return size(a) < size(b) && extents[a].min.u >= extents[b].min.u && extents[a].max.u <= extents[b].max.u &&
               extents[a].min.v >= extents[b].min.v && extents[a].max.v <= extents[b].max.v;
    };
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return extents[a].min.u < extents[b].min.u; });
    std::vector<std::size_t> out;
    std::vector<bool> isDone(parts_.size(), false);
    const auto take = [&](const auto& self, std::size_t part) -> void {
        if (isDone[part]) {
            return;
        }
        isDone[part] = true;
        for (const auto other : order) {
            if (other != part && isIn(other, part)) {
                self(self, other);
            }
        }
        out.push_back(part);
    };
    for (const auto part : order) {
        take(take, part);
    }
    return out;
}

FlatPaths FlatPlanner::Run() {
    for (const auto part : Order()) {
        for (const auto& hole : parts_[part].holes) {
            CutLoop(hole, true);
        }
        CutLoop(parts_[part].border, false);
    }
    out_.notes.assign(notes_.begin(), notes_.end());
    if (out_.motions.empty()) {
        out_.problem = "There is nothing to cut.";
    }
    return std::move(out_);
}

} // namespace

double GapFor(double gap, const FlatProcess& process, MachineKind kind) noexcept {
    constexpr double kStays = 1.0;
    const double width = process.Width(kind);
    return gap < width ? width + kStays : gap;
}

std::string ProblemOf(const FlatProcess& process, const Machine& machine, const Sheet& sheet) {
    const auto good = [](double value) { return std::isfinite(value) && value > 0.0; };
    const auto notNegative = [](double value) { return std::isfinite(value) && value >= 0.0; };
    if (!good(process.feed)) {
        return "The feed must be more than 0.";
    }
    if (sheet.gap < process.Width(machine.kind)) {
        return "The gap between the parts must be at least as wide as the cut.";
    }
    if (machine.kind == MachineKind::Mill) {
        if (auto problem = ProblemOf(process.tool); !problem.empty()) {
            return problem;
        }
        if (!good(process.stepdown) || process.stepdown > process.tool.cutLength || sheet.thickness / process.stepdown > 1000.0) {
            return "The stepdown must be more than 0 and at most the length of the cutting edges.";
        }
        if (!good(process.plunge) || !good(process.spindle) || !notNegative(process.below) || process.below > 20.0) {
            return "The feeds and the spindle speed must be more than 0.";
        }
        if (process.tabs < 0 || process.tabs > 100 ||
            (process.tabs > 0 && !(good(process.tabWidth) && good(process.tabHeight) && process.tabHeight < sheet.thickness))) {
            return "The tabs must be thinner than the sheet.";
        }
        return {};
    }
    if (!good(process.kerf) || process.kerf > 20.0) {
        return "The width of the cut must be between 0 and 20 mm.";
    }
    if (!notNegative(process.leadIn) || !notNegative(process.leadOut) || !notNegative(process.pierceTime)) {
        return "The lead-in, the lead-out and the time to pierce cannot be negative.";
    }
    if (machine.kind == MachineKind::Laser && (!good(process.power) || process.passes < 1 || process.passes > 100)) {
        return "The laser needs a power and between 1 and 100 passes.";
    }
    if (machine.kind == MachineKind::Plasma && (!good(process.pierceHeight) || !good(process.cutHeight) || process.pierceHeight > kSafe ||
                                                process.cutHeight > process.pierceHeight)) {
        return "The torch must cut lower than it pierces, and pierce at most 5 mm above the sheet.";
    }
    return {};
}

FlatPaths MakeFlatPaths(const std::vector<FlatOutline>& placed, const FlatProcess& process, const Machine& machine, const Sheet& sheet) {
    FlatPaths out;
    out.problem = ProblemOf(process, machine, sheet);
    return out.problem.empty() ? FlatPlanner(placed, process, machine, sheet).Run() : out;
}

} // namespace spark3d::machining
