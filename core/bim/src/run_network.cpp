#include "run_network.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kBend = 0.4;   // Parts of the speed's pressure that a bend loses, and a branch. Usual values for a first estimate
constexpr double kBranch = 1.0;

double Along(const PartForm& run, const Vec3& p) {
    const auto axes = AxesOf(run);
    const Vec3& a = run.line[0];
    return (p.x - a.x) * axes.along.x + (p.y - a.y) * axes.along.y + (p.z - a.z) * axes.along.z;
}

class TreeBuilder {
public:
    explicit TreeBuilder(const std::vector<IfcElement>& parts) : parts_(parts), joints_(RunJointsOf(parts)), pieces_(joints_.size()), devices_(joints_.size()) {
        AddPieces();
        AddDevices();
    }

    std::vector<RunTree> Run() {
        std::vector<RunTree> out;
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const auto* kind = EquipmentKindOf(parts_[i]);
            if (!kind || !kind->isSource || kind->service == Service::Power) {
                continue;
            }
            for (std::size_t j = 0; j < joints_.size(); ++j) { // The flow and the return, or fresh and used air, are trees of their own.
                if (!isSeen_.contains(j) && std::find(devices_[j].begin(), devices_[j].end(), i) != devices_[j].end()) {
                    out.push_back(TreeFrom(i, j, kind->service));
                }
            }
        }
        return out;
    }

private:
    struct Edge {
        std::size_t run = 0;
        std::size_t from = 0;
        std::size_t to = 0;
        double length = 0.0;
    };

    void AddPieces() {
        std::map<std::size_t, std::vector<std::pair<double, std::size_t>>> onRun;
        for (std::size_t j = 0; j < joints_.size(); ++j) {
            for (const auto& end : joints_[j].ends) {
                onRun[end.run].push_back({Along(*parts_[end.run].form, joints_[j].at), j});
            }
            if (joints_[j].through) {
                onRun[*joints_[j].through].push_back({Along(*parts_[*joints_[j].through].form, joints_[j].at), j});
            }
        }
        for (auto& [run, places] : onRun) {
            std::sort(places.begin(), places.end());
            for (std::size_t i = 1; i < places.size(); ++i) {
                pieces_[places[i - 1].second].push_back(edges_.size());
                pieces_[places[i].second].push_back(edges_.size());
                edges_.push_back({run, places[i - 1].second, places[i].second, places[i].first - places[i - 1].first});
            }
        }
    }

    void AddDevices() {
        constexpr double kNear = 0.005;
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const auto* kind = EquipmentKindOf(parts_[i]);
            if (!kind || kind->service == Service::Power) {
                continue;
            }
            const auto type = kind->service == Service::Air ? IfcElementType::Duct : IfcElementType::Pipe;
            const auto& box = parts_[i].bounds;
            for (std::size_t j = 0; j < joints_.size(); ++j) {
                const Vec3& p = joints_[j].at;
                const bool isIn = p.x > box.min.x - kNear && p.x < box.max.x + kNear && p.y > box.min.y - kNear && p.y < box.max.y + kNear && p.z > box.min.z - kNear && p.z < box.max.z + kNear;
                if (isIn && parts_[joints_[j].ends.front().run].type == type) {
                    devices_[j].push_back(i);
                }
            }
        }
    }

    /// What the flow loses on its way out of one piece into the next
    [[nodiscard]] double LossBetween(const Edge& before, const Edge& next, std::size_t joint) const {
        if (before.run == next.run) {
            return 0.0;
        }
        const Vec3 a = AxesOf(*parts_[before.run].form).along;
        const Vec3 b = AxesOf(*parts_[next.run].form).along;
        const double turn = std::abs(a.x * b.x + a.y * b.y + a.z * b.z);
        if (turn > 0.985) { // Less than 10 degrees
            return 0.0;
        }
        return joints_[joint].through || joints_[joint].ends.size() > 2 ? kBranch : kBend;
    }

    RunTree TreeFrom(std::size_t source, std::size_t start, Service service) {
        RunTree tree;
        tree.source = source;
        tree.service = service;
        std::map<std::size_t, std::size_t> placeOf; // Of an edge in the tree
        std::deque<std::pair<std::size_t, std::optional<std::size_t>>> waiting{{start, std::nullopt}};
        std::set<std::size_t> counted;
        isSeen_.insert(start);
        while (!waiting.empty()) {
            const auto [joint, by] = waiting.front();
            waiting.pop_front();
            for (const std::size_t e : pieces_[joint]) {
                if (placeOf.contains(e)) {
                    continue;
                }
                const auto& edge = edges_[e];
                const std::size_t next = edge.from == joint ? edge.to : edge.from;
                const std::size_t at = tree.pieces.size();
                placeOf[e] = at;
                RunTree::Piece piece{edge.run, by ? placeOf[*by] : at, edge.length, by ? LossBetween(edges_[*by], edge, joint) : 0.0, 0.0, 0.0, {}};
                if (!isSeen_.insert(next).second) {
                    tree.isRing = true;
                } else {
                    for (const std::size_t device : devices_[next]) {
                        const auto* kind = EquipmentKindOf(parts_[device]);
                        if (!kind->isSource && kind->service == service && counted.insert(device).second) { // Once, also with two joints in it
                            const double demand = service == Service::Heat ? HeatOf(parts_[device]) : FlowOf(parts_[device]);
                            piece.demand += demand;
                            piece.largest = std::max(piece.largest, demand);
                            piece.devices.push_back(device);
                        }
                    }
                    waiting.push_back({next, e});
                }
                tree.pieces.push_back(std::move(piece));
            }
        }
        for (std::size_t i = tree.pieces.size(); i-- > 0;) {
            auto& before = tree.pieces[tree.pieces[i].before];
            if (&before != &tree.pieces[i]) {
                before.demand += tree.pieces[i].demand;
                before.largest = std::max(before.largest, tree.pieces[i].largest);
            }
        }
        return tree;
    }

    const std::vector<IfcElement>& parts_;
    std::vector<RunJoint> joints_;
    std::vector<Edge> edges_;
    std::vector<std::vector<std::size_t>> pieces_;  // By joint
    std::vector<std::vector<std::size_t>> devices_; // By joint
    std::set<std::size_t> isSeen_;
};

} // namespace

std::vector<RunTree> RunTreesOf(const std::vector<IfcElement>& parts) {
    return TreeBuilder(parts).Run();
}

} // namespace spark3d::bim
