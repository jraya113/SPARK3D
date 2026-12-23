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

Result<std::vector<FrameLine>> SlopeLines(const std::vector<FrameLine>& lines, const SlopeSpec& spec, const std::vector<Vec3>& fixed) {
    using Out = Result<std::vector<FrameLine>>;
    const Vec3 up = Unit(spec.up);
    Network net = Connect(lines);
    // The ends of the main line, which is the first that does not leave from the side of another one.
    std::vector<std::size_t> ends;
    for (const auto& run : Runs(net, true)) {
        if (ends.empty() && !run.closed && net.at[run.first].size() == 1 && net.at[run.last].size() == 1) {
            ends = {run.first, run.last};
        }
    }
    for (std::size_t n = 0; ends.size() < 2 && n < net.nodes.size(); ++n) {
        if (net.at[n].size() == 1) {
            ends.push_back(n);
        }
    }
    if (ends.empty() || Norm(up) < 0.5 || spec.percent < 0.0 || spec.percent > 50.0) {
        return Out::Failure(ends.empty() ? "A closed loop cannot drain" : "The slope can be up to 50 %");
    }
    const auto nodeAt = [&](const Vec3& at) {
        const auto it = std::ranges::min_element(net.nodes, {}, [&](const Vec3& n) { return Norm(Minus(n, at)); });
        return static_cast<std::size_t>(it - net.nodes.begin());
    };
    const std::size_t outlet = fixed.empty() ? (spec.toFirst ? ends.front() : ends.back())
                                             : nodeAt(spec.toFirst ? fixed.front() : fixed.back());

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
    std::vector<Lift> lifts(net.nodes.size());
    std::vector<Part> parts{{0.0, outlet, outlet}};
    std::vector<bool> used(net.lines.size(), false);
    std::vector<bool> upright(net.lines.size(), false);
    lifts[outlet].seen = true;
    std::vector<std::size_t> open{outlet};
    for (std::size_t next = 0; next < open.size(); ++next) {
        const std::size_t here = open[next];
        for (const End& end : net.at[here]) {
            if (used[end.line]) {
                continue;
            }
            used[end.line] = true;
            const FrameLine& line = net.lines[end.line];
            const std::size_t other = net.nodesOf[end.line][static_cast<std::size_t>(1 - end.end)];
            if (lifts[other].seen) {
                return Out::Failure("A closed loop cannot drain");
            }
            if (line.arc && Norm(Cross(line.axis, up)) < 1.0e-6) {
                return Out::Failure("A level arc cannot slope. Draw a corner instead, the pipe bends there");
            }
            const Vec3 way = Minus(line.to, line.from);
            const double rise = std::abs(Dot(way, up));
            const double level = Norm(Cross(way, up));
            upright[end.line] = !line.arc && level < kSame;
            lifts[other] = {lifts[here].part, lifts[here].inPart, true};
            if (upright[end.line]) {
                parts.push_back({std::nullopt, here, other});
                lifts[other] = {parts.size() - 1, 0.0, true};
            } else if (!line.arc && rise < kSame) {
                lifts[other].inPart += 0.01 * spec.percent * level;
            }
            open.push_back(other);
        }
    }
    if (open.size() != net.nodes.size()) {
        return Out::Failure("The lines of a sloped pipe must hang together");
    }
    for (const auto& at : fixed) {
        const std::size_t node = nodeAt(at);
        auto& part = parts[lifts[node].part];
        const double lift = -lifts[node].inPart;
        if (node != outlet && part.lift && std::abs(*part.lift - lift) > kSame) {
            return Out::Failure("Both ends of this pipe have a fixed height, so it needs an upright part between them that can "
                                "take up the slope");
        }
        part.lift = lift;
    }
    const auto liftOf = [&](std::size_t node) { return parts[lifts[node].part].lift.value_or(0.0) + lifts[node].inPart; };
    for (auto& part : parts) { // In the order from the outlet, so the part that this one hangs on is done
        if (!part.lift) {
            part.lift = liftOf(part.hangsOn) - lifts[part.by].inPart;
        }
    }
    for (std::size_t i = 0; i < net.lines.size(); ++i) {
        FrameLine& line = net.lines[i];
        const double from = liftOf(net.nodesOf[i][0]);
        const double to = liftOf(net.nodesOf[i][1]);
        const double before = Dot(Minus(line.to, line.from), up);
        if (upright[i] && (before + to - from) * before <= 0.0) {
            return Out::Failure("There is not enough height for this slope");
        }
        line.from = Add(line.from, up, from);
        line.to = Add(line.to, up, to);
        line.center = Add(line.center, up, from);
    }
    return Out::Success(std::move(net.lines));
}

} // namespace spark3d::generators
