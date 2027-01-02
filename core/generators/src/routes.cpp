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

/// Leads the wires of a harness along its lines
class HarnessBuilding {
public:
    HarnessBuilding(const std::vector<FrameLine>& lines, const HarnessSpec& spec, bool withShapes)
        : lines_(lines), spec_(spec), withShapes_(withShapes) {}

    Result<Harness> Run();

private:
    using Out = Result<Harness>;

    std::string LeadWires();
    std::string MakeRuns();
    Result<Harness> AddBranches();

    const std::vector<FrameLine>& lines_;
    const HarnessSpec& spec_;
    bool withShapes_;
    Network net_;
    std::vector<route::Run> runs_;
    std::vector<std::size_t> ends_;
    std::vector<double> lengths_; // Of each run, with sharp corners. Only to find the shortest way
    std::vector<std::vector<double>> inRun_;
    std::vector<std::vector<int>> wiresIn_;
    std::vector<std::vector<std::size_t>> ways_;
    Harness harness_;
    std::vector<Shape> shapes_;
    std::vector<double> real_;
    std::vector<double> thickestAt_;
};

Result<Harness> HarnessBuilding::Run() {
    if (lines_.empty()) {
        return Out::Failure("Select the lines of the route");
    }
    if (spec_.wires.empty()) {
        return Out::Failure("Add at least one wire");
    }
    net_ = Connect(lines_);
    runs_ = Runs(net_, false);
    for (std::size_t n = 0; n < net_.nodes.size(); ++n) {
        if (net_.at[n].size() == 1) {
            ends_.push_back(n);
        }
    }
    for (const auto& run : runs_) {
        double length = 0.0;
        for (const auto& line : run.lines) {
            length += line.arc ? ArcAngle(line) * Norm(Minus(line.from, line.center)) : Norm(Minus(line.to, line.from));
        }
        lengths_.push_back(length);
    }

    inRun_ = std::vector<std::vector<double>>(runs_.size());
    wiresIn_ = std::vector<std::vector<int>>(runs_.size());
    if (const std::string problem = LeadWires(); !problem.empty()) {
        return Out::Failure(problem);
    }

    real_ = std::vector<double>(runs_.size(), 0.0);
    thickestAt_ = std::vector<double>(net_.nodes.size(), 0.0);
    if (const std::string problem = MakeRuns(); !problem.empty()) {
        return Out::Failure(problem);
    }
    return AddBranches();
}

std::string HarnessBuilding::LeadWires() {
    for (std::size_t w = 0; w < spec_.wires.size(); ++w) {
        const auto& wire = spec_.wires[w];
        const std::string name = "Wire " + std::to_string(w + 1);
        const auto count = static_cast<int>(ends_.size());
        if (wire.from < 0 || wire.to < 0 || wire.from >= count || wire.to >= count || wire.from == wire.to) {
            return name + " needs two different ends of the route";
        }
        const double diameter = WireDiameter(wire.area);
        if (wire.area <= 0.0 || diameter <= 0.0) {
            return name + " has no such size";
        }
        // Dijkstra, on a handful of nodes
        const double far = std::numeric_limits<double>::max();
        std::vector<double> distance(net_.nodes.size(), far);
        std::vector<std::size_t> by(net_.nodes.size(), runs_.size());
        std::set<std::size_t> open;
        const std::size_t goal = ends_[static_cast<std::size_t>(wire.to)];
        std::size_t here = ends_[static_cast<std::size_t>(wire.from)];
        distance[here] = 0.0;
        open.insert(here);
        while (!open.empty()) {
            here = *std::min_element(open.begin(), open.end(),
                                     [&](std::size_t a, std::size_t b) { return distance[a] < distance[b]; });
            open.erase(here);
            for (std::size_t r = 0; r < runs_.size(); ++r) {
                if (runs_[r].first != here && runs_[r].last != here) {
                    continue;
                }
                const std::size_t other = runs_[r].first == here ? runs_[r].last : runs_[r].first;
                if (distance[here] + lengths_[r] < distance[other]) {
                    distance[other] = distance[here] + lengths_[r];
                    by[other] = r;
                    open.insert(other);
                }
            }
        }
        if (distance[goal] == far) {
            return "The route does not connect the ends of " + name;
        }
        ways_.emplace_back();
        for (std::size_t n = goal; by[n] < runs_.size() && distance[n] > 0.0;) {
            const std::size_t r = by[n];
            ways_.back().push_back(r);
            inRun_[r].push_back(diameter);
            wiresIn_[r].push_back(static_cast<int>(w));
            n = runs_[r].first == n ? runs_[r].last : runs_[r].first;
        }
    }
    return {};
}

std::string HarnessBuilding::MakeRuns() {
    for (std::size_t r = 0; r < runs_.size(); ++r) {
        if (inRun_[r].empty()) {
            continue; // No wire goes there.
        }
        const double diameter = BundleDiameter(inRun_[r]) + 2.0 * spec_.sleeve;
        auto pieces = PiecesOf(runs_[r], std::max(0.51, spec_.bendFactor) * diameter);
        if (!pieces) {
            return pieces.error;
        }
        HarnessRun run{runs_[r].first, runs_[r].last, -1, -1, 0.0, diameter, wiresIn_[r]};
        for (const bool atStart : {true, false}) {
            const auto end = std::find(ends_.begin(), ends_.end(), atStart ? runs_[r].first : runs_[r].last);
            const auto index = static_cast<std::size_t>(end - ends_.begin());
            if (end != ends_.end()) {
                (atStart ? run.firstEnd : run.lastEnd) = static_cast<int>(index);
            }
            if (end == ends_.end() || index >= spec_.connectors.size() || spec_.connectors[index] == ConnectorKind::None) {
                continue;
            }
            Piece& piece = atStart ? pieces.value.front() : pieces.value.back();
            const double needed = ConnectorLength(spec_.pitch);
            if (piece.bend || piece.length < needed + (runs_[r].lines.size() == 1 ? needed : 0.0)) {
                return "The connector at end " + std::to_string(index + 1) +
                       " needs a longer straight part of the cable";
            }
            const Vec3 out = Unit(atStart ? Minus(piece.from, piece.to) : Minus(piece.to, piece.from));
            const Vec3 front = atStart ? piece.from : piece.to;
            const int contacts = index < spec_.contacts.size() ? spec_.contacts[index] : 0;
            HarnessConnector connector{static_cast<int>(index),
                                       {spec_.connectors[index], contacts > 0 ? contacts : static_cast<int>(inRun_[r].size()), spec_.pitch, diameter},
                                       {}};
            if (withShapes_) {
                const auto shape = MakeConnector(connector.spec, front, out);
                if (!shape) {
                    return shape.error;
                }
                connector.shape = shape.value;
            }
            harness_.connectors.push_back(std::move(connector));
            // The bundle ends inside the connector. The wires go on to its contacts.
            (atStart ? piece.from : piece.to) = Add(front, out, -ConnectorDepth(spec_.pitch));
        }
        for (const auto& piece : pieces.value) {
            real_[r] += piece.length;
            if (!withShapes_) {
                continue;
            }
            const auto shape = Sweep(piece, diameter, 0.0);
            if (!shape) {
                return shape.error;
            }
            shapes_.push_back(shape.value);
        }
        run.length = real_[r];
        harness_.runs.push_back(std::move(run));
        harness_.thickest = std::max(harness_.thickest, diameter);
        for (const std::size_t n : {runs_[r].first, runs_[r].last}) {
            thickestAt_[n] = std::max(thickestAt_[n], diameter);
        }
    }
    return {};
}

Result<Harness> HarnessBuilding::AddBranches() {
    for (std::size_t n = 0; withShapes_ && n < net_.nodes.size(); ++n) {
        if (net_.at[n].size() > 2 && thickestAt_[n] > 0.0) { // A knot where the branches part
            const auto knot = KernelAdapter::MakeSphere(0.55 * thickestAt_[n], net_.nodes[n]);
            if (!knot) {
                return Out::Failure(knot.error);
            }
            shapes_.push_back(knot.value);
        }
    }
    if (withShapes_) {
        const auto all = kernel::UniteSolids(shapes_);
        if (!all) {
            return Out::Failure(all.error);
        }
        harness_.shape = all.value;
    }
    for (const auto& way : ways_) {
        double length = spec_.slack;
        for (const std::size_t r : way) {
            length += real_[r];
        }
        harness_.wireLengths.push_back(length);
    }
    std::ranges::sort(harness_.connectors, {}, &HarnessConnector::end);
    return Out::Success(std::move(harness_));
}

Result<Harness> BuildHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec, bool withShapes) {
    return HarnessBuilding(lines, spec, withShapes).Run();
}

} // namespace

Result<Harness> MakeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, true);
}

Result<Harness> DescribeHarness(const std::vector<FrameLine>& lines, const HarnessSpec& spec) {
    return BuildHarness(lines, spec, false);
}

} // namespace spark3d::generators
