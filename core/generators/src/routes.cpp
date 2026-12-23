#include "route_network.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <utility>

namespace spark3d::generators {

using namespace route;
using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec3;

// --- Cable harness ---

const std::vector<WireSize>& WireSizes() {
    static const std::vector<WireSize> sizes{{0.35, 1.3}, {0.5, 1.6}, {0.75, 1.9}, {1.0, 2.1}, {1.5, 2.4}, {2.5, 3.0},
                                             {4.0, 3.7},  {6.0, 4.3}, {10.0, 6.0}, {16.0, 7.2}, {25.0, 8.7}};
    return sizes;
}

double WireDiameter(double area) {
    const auto& sizes = WireSizes();
    const auto it = std::find_if(sizes.begin(), sizes.end(), [&](const WireSize& s) { return s.area >= area - 1.0e-6; });
    return it == sizes.end() ? 0.0 : it->diameter;
}

double BundleDiameter(const std::vector<double>& diameters) {
    double squares = 0.0;
    for (const double d : diameters) {
        squares += d * d;
    }
    // Round wires fill about 70 % of the bundle.
    return diameters.size() == 1 ? diameters.front() : 1.2 * std::sqrt(squares);
}

std::vector<RouteEnd> RouteEnds(const std::vector<FrameLine>& lines) {
    const Network net = Connect(lines);
    std::vector<RouteEnd> ends;
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() == 1) {
            const End& end = net.at[n].front();
            const FrameLine& line = net.lines[end.line];
            ends.push_back({net.nodes[n], Minus({}, net.Leaving(end)), line.arc ? 0.0 : Norm(Minus(line.to, line.from))});
        }
    }
    return ends;
}

std::vector<Vec3> HarnessEnds(const std::vector<FrameLine>& lines) {
    std::vector<Vec3> places;
    for (const auto& end : RouteEnds(lines)) {
        places.push_back(end.at);
    }
    return places;
}

namespace {

Result<Harness> BuildHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec, bool withShapes) {
    using Out = Result<Harness>;
    if (lines.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    if (spec.wires.empty()) {
        return Out::Failure("Add at least one wire");
    }
    const Network net = Connect(lines);
    const auto runs = Runs(net, false);
    std::vector<std::size_t> ends;
    for (std::size_t n = 0; n < net.nodes.size(); ++n) {
        if (net.at[n].size() == 1) {
            ends.push_back(n);
        }
    }
    std::vector<double> lengths; // Of each run, with sharp corners. Only to find the shortest way
    for (const auto& run : runs) {
        double length = 0.0;
        for (const auto& line : run.lines) {
            length += line.arc ? ArcAngle(line) * Norm(Minus(line.from, line.center)) : Norm(Minus(line.to, line.from));
        }
        lengths.push_back(length);
    }

    std::vector<std::vector<double>> inRun(runs.size());
    std::vector<std::vector<int>> wiresIn(runs.size());
    std::vector<std::vector<std::size_t>> ways;
    for (std::size_t w = 0; w < spec.wires.size(); ++w) {
        const auto& wire = spec.wires[w];
        const std::string name = "Wire " + std::to_string(w + 1);
        const auto count = static_cast<int>(ends.size());
        if (wire.from < 0 || wire.to < 0 || wire.from >= count || wire.to >= count || wire.from == wire.to) {
            return Out::Failure(name + " needs two different ends of the route");
        }
        const double diameter = WireDiameter(wire.area);
        if (wire.area <= 0.0 || diameter <= 0.0) {
            return Out::Failure(name + " has no such size");
        }
        // Dijkstra, on a handful of nodes
        const double far = std::numeric_limits<double>::max();
        std::vector<double> distance(net.nodes.size(), far);
        std::vector<std::size_t> by(net.nodes.size(), runs.size());
        std::set<std::size_t> open;
        const std::size_t goal = ends[static_cast<std::size_t>(wire.to)];
        std::size_t here = ends[static_cast<std::size_t>(wire.from)];
        distance[here] = 0.0;
        open.insert(here);
        while (!open.empty()) {
            here = *std::min_element(open.begin(), open.end(),
                                     [&](std::size_t a, std::size_t b) { return distance[a] < distance[b]; });
            open.erase(here);
            for (std::size_t r = 0; r < runs.size(); ++r) {
                if (runs[r].first != here && runs[r].last != here) {
                    continue;
                }
                const std::size_t other = runs[r].first == here ? runs[r].last : runs[r].first;
                if (distance[here] + lengths[r] < distance[other]) {
                    distance[other] = distance[here] + lengths[r];
                    by[other] = r;
                    open.insert(other);
                }
            }
        }
        if (distance[goal] == far) {
            return Out::Failure("The route does not connect the ends of " + name);
        }
        ways.emplace_back();
        for (std::size_t n = goal; by[n] < runs.size() && distance[n] > 0.0;) {
            const std::size_t r = by[n];
            ways.back().push_back(r);
            inRun[r].push_back(diameter);
            wiresIn[r].push_back(static_cast<int>(w));
            n = runs[r].first == n ? runs[r].last : runs[r].first;
        }
    }

    Harness harness;
    std::vector<Shape> shapes;
    std::vector<double> real(runs.size(), 0.0);
    std::vector<double> thickestAt(net.nodes.size(), 0.0);
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (inRun[r].empty()) {
            continue; // No wire goes there.
        }
        const double diameter = BundleDiameter(inRun[r]) + 2.0 * spec.sleeve;
        auto pieces = PiecesOf(runs[r], std::max(0.51, spec.bendFactor) * diameter);
        if (!pieces) {
            return Out::Failure(pieces.error);
        }
        HarnessRun run{runs[r].first, runs[r].last, -1, -1, 0.0, diameter, wiresIn[r]};
        for (const bool atStart : {true, false}) {
            const auto end = std::find(ends.begin(), ends.end(), atStart ? runs[r].first : runs[r].last);
            const auto index = static_cast<std::size_t>(end - ends.begin());
            if (end != ends.end()) {
                (atStart ? run.firstEnd : run.lastEnd) = static_cast<int>(index);
            }
            if (end == ends.end() || index >= spec.connectors.size() || spec.connectors[index] == ConnectorKind::None) {
                continue;
            }
            Piece& piece = atStart ? pieces.value.front() : pieces.value.back();
            const double needed = ConnectorLength(spec.pitch);
            if (piece.bend || piece.length < needed + (runs[r].lines.size() == 1 ? needed : 0.0)) {
                return Out::Failure("The connector at end " + std::to_string(index + 1) +
                                    " needs a longer straight part of the cable");
            }
            const Vec3 out = Unit(atStart ? Minus(piece.from, piece.to) : Minus(piece.to, piece.from));
            const Vec3 front = atStart ? piece.from : piece.to;
            const int contacts = index < spec.contacts.size() ? spec.contacts[index] : 0;
            HarnessConnector connector{static_cast<int>(index),
                                       {spec.connectors[index], contacts > 0 ? contacts : static_cast<int>(inRun[r].size()), spec.pitch, diameter},
                                       {}};
            if (withShapes) {
                const auto shape = MakeConnector(connector.spec, front, out);
                if (!shape) {
                    return Out::Failure(shape.error);
                }
                connector.shape = shape.value;
            }
            harness.connectors.push_back(std::move(connector));
            // The bundle ends inside the connector. The wires go on to its contacts.
            (atStart ? piece.from : piece.to) = Add(front, out, -ConnectorDepth(spec.pitch));
        }
        for (const auto& piece : pieces.value) {
            real[r] += piece.length;
            if (!withShapes) {
                continue;
            }
            const auto shape = Sweep(piece, diameter, 0.0);
            if (!shape) {
                return Out::Failure(shape.error);
            }
            shapes.push_back(shape.value);
        }
        run.length = real[r];
        harness.runs.push_back(std::move(run));
        harness.thickest = std::max(harness.thickest, diameter);
        for (const std::size_t n : {runs[r].first, runs[r].last}) {
            thickestAt[n] = std::max(thickestAt[n], diameter);
        }
    }
    for (std::size_t n = 0; withShapes && n < net.nodes.size(); ++n) {
        if (net.at[n].size() > 2 && thickestAt[n] > 0.0) { // A knot where the branches part
            const auto knot = KernelAdapter::MakeSphere(0.55 * thickestAt[n], net.nodes[n]);
            if (!knot) {
                return Out::Failure(knot.error);
            }
            shapes.push_back(knot.value);
        }
    }
    if (withShapes) {
        const auto all = kernel::UniteSolids(shapes);
        if (!all) {
            return Out::Failure(all.error);
        }
        harness.shape = all.value;
    }
    for (const auto& way : ways) {
        double length = spec.slack;
        for (const std::size_t r : way) {
            length += real[r];
        }
        harness.wireLengths.push_back(length);
    }
    std::ranges::sort(harness.connectors, {}, &HarnessConnector::end);
    return Out::Success(std::move(harness));
}

} // namespace

Result<Harness> MakeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, true);
}

Result<Harness> DescribeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, false);
}

} // namespace spark3d::generators
