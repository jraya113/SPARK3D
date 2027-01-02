#include "route_network.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>

namespace spark3d::generators {

using namespace route;
using kernel::Result;
using kernel::Vec3;

namespace {

/// Gives lines of a pipe a slope
class LineSloping {
public:
    LineSloping(const std::vector<FrameLine>& lines, const SlopeSpec& spec, const std::vector<Vec3>& fixed)
        : lines_(lines), spec_(spec), fixed_(fixed) {}

    Result<std::vector<FrameLine>> Run();

private:
    using Out = Result<std::vector<FrameLine>>;

    // Parts of the route between upright pipes keep together. Each upright pipe can become longer or shorter.
    struct Lift {
        std::size_t part = 0;
        double inPart = 0.0;
        bool seen = false;
    };

    struct Part {
        std::optional<double> lift;
        std::size_t hangsOn = 0; // The node at the other end of its upright pipe, and its own
        std::size_t by = 0;
    };

    std::size_t NodeAt(const Vec3& at);
    std::string LiftParts();
    std::string MoveLines();

    const std::vector<FrameLine>& lines_;
    const SlopeSpec& spec_;
    const std::vector<Vec3>& fixed_;
    Vec3 up_;
    Network net_;
    std::size_t outlet_ = 0;
    std::vector<Lift> lifts_;
    std::vector<Part> parts_;
    std::vector<bool> used_;
    std::vector<bool> upright_;
    std::vector<std::size_t> open_;
};

Result<std::vector<FrameLine>> LineSloping::Run() {
    up_ = Unit(spec_.up);
    net_ = Connect(lines_);
    // The ends of the main line, which is the first that does not leave from the side of another one.
    std::vector<std::size_t> ends;
    for (const auto& run : Runs(net_, true)) {
        if (ends.empty() && !run.closed && net_.at[run.first].size() == 1 && net_.at[run.last].size() == 1) {
            ends = {run.first, run.last};
        }
    }
    for (std::size_t n = 0; ends.size() < 2 && n < net_.nodes.size(); ++n) {
        if (net_.at[n].size() == 1) {
            ends.push_back(n);
        }
    }
    if (ends.empty() || Norm(up_) < 0.5 || spec_.percent < 0.0 || spec_.percent > 50.0) {
        return Out::Failure(ends.empty() ? "A closed loop cannot drain" : "The slope can be up to 50 %");
    }
    outlet_ = fixed_.empty() ? (spec_.toFirst ? ends.front() : ends.back())
                             : NodeAt(spec_.toFirst ? fixed_.front() : fixed_.back());

    lifts_ = std::vector<Lift>(net_.nodes.size());
    parts_ = std::vector<Part>{{0.0, outlet_, outlet_}};
    used_ = std::vector<bool>(net_.lines.size(), false);
    upright_ = std::vector<bool>(net_.lines.size(), false);
    lifts_[outlet_].seen = true;
    open_ = std::vector<std::size_t>{outlet_};
    if (const std::string problem = LiftParts(); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (const std::string problem = MoveLines(); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Out::Success(std::move(net_.lines));
}

std::size_t LineSloping::NodeAt(const Vec3& at) {
    const auto it = std::ranges::min_element(net_.nodes, {}, [&](const Vec3& n) { return Norm(Minus(n, at)); });
    return static_cast<std::size_t>(it - net_.nodes.begin());
}

std::string LineSloping::LiftParts() {
    for (std::size_t next = 0; next < open_.size(); ++next) {
        const std::size_t here = open_[next];
        for (const End& end : net_.at[here]) {
            if (used_[end.line]) {
                continue;
            }
            used_[end.line] = true;
            const FrameLine& line = net_.lines[end.line];
            const std::size_t other = net_.nodesOf[end.line][static_cast<std::size_t>(1 - end.end)];
            if (lifts_[other].seen) {
                return "A closed loop cannot drain";
            }
            if (line.arc && Norm(Cross(line.axis, up_)) < 1.0e-6) {
                return "A level arc cannot slope. Draw a corner instead, the pipe bends there";
            }
            const Vec3 way = Minus(line.to, line.from);
            const double rise = std::abs(Dot(way, up_));
            const double level = Norm(Cross(way, up_));
            upright_[end.line] = !line.arc && level < kSame;
            lifts_[other] = {lifts_[here].part, lifts_[here].inPart, true};
            if (upright_[end.line]) {
                parts_.push_back({std::nullopt, here, other});
                lifts_[other] = {parts_.size() - 1, 0.0, true};
            } else if (!line.arc && rise < kSame) {
                lifts_[other].inPart += 0.01 * spec_.percent * level;
            }
            open_.push_back(other);
        }
    }
    return {};
}

std::string LineSloping::MoveLines() {
    if (open_.size() != net_.nodes.size()) {
        return "The lines of a sloped pipe must hang together";
    }
    for (const auto& at : fixed_) {
        const std::size_t node = NodeAt(at);
        auto& part = parts_[lifts_[node].part];
        const double lift = -lifts_[node].inPart;
        if (node != outlet_ && part.lift && std::abs(*part.lift - lift) > kSame) {
            return "Both ends of this pipe have a fixed height, so it needs an upright part between them that can "
                   "take up the slope";
        }
        part.lift = lift;
    }
    const auto liftOf = [&](std::size_t node) { return parts_[lifts_[node].part].lift.value_or(0.0) + lifts_[node].inPart; };
    for (auto& part : parts_) { // In the order from the outlet, so the part that this one hangs on is done
        if (!part.lift) {
            part.lift = liftOf(part.hangsOn) - lifts_[part.by].inPart;
        }
    }
    for (std::size_t i = 0; i < net_.lines.size(); ++i) {
        FrameLine& line = net_.lines[i];
        const double from = liftOf(net_.nodesOf[i][0]);
        const double to = liftOf(net_.nodesOf[i][1]);
        const double before = Dot(Minus(line.to, line.from), up_);
        if (upright_[i] && (before + to - from) * before <= 0.0) {
            return "There is not enough height for this slope";
        }
        line.from = Add(line.from, up_, from);
        line.to = Add(line.to, up_, to);
        line.center = Add(line.center, up_, from);
    }
    return {};
}

} // namespace

Result<std::vector<FrameLine>> SlopeLines(const std::vector<FrameLine>& lines, const SlopeSpec& spec, const std::vector<Vec3>& fixed) {
    return LineSloping(lines, spec, fixed).Run();
}

} // namespace spark3d::generators
