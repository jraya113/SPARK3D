#include "impact_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// The results: stress, stretch and movement at the nodes.
namespace spark3d::simulation::impacts {

namespace {

constexpr double kEarth = 9810.0;         // mm/s2

} // namespace

std::vector<Stress> Impact::StressNow() const {
    return AtNodes([](const Element& e) {
        return std::array{e.points[0].stress, e.points[1].stress, e.points[2].stress, e.points[3].stress};
    });
}

std::vector<double> Impact::StretchNow() const {
    if (std::ranges::none_of(laws_, [](const Law& l) { return l.yield > 0.0; })) {
        return {};
    }
    const auto all = AtNodes([](const Element& e) {
        std::array<Stress, 4> out{};
        for (std::size_t i = 0; i < 4; ++i) {
            out[i][0] = e.points[i].stretch;
        }
        return out;
    });
    std::vector<double> out;
    out.reserve(all.size());
    for (const auto& s : all) {
        out.push_back(std::max(0.0, s[0]));
    }
    return out;
}

void Impact::LeaveFlightOut(std::vector<Vec3>& moved) const {
    double mass = 0.0;
    Vec3 middle;
    Vec3 way;
    for (std::size_t n = 0; n < moved.size(); ++n) {
        mass += ownMass_[n];
        middle = Plus(middle, Times(mesh_.nodes[n], ownMass_[n]));
        way = Plus(way, Times(moved[n], ownMass_[n]));
    }
    middle = Times(middle, 1.0 / mass);
    way = Times(way, 1.0 / mass);
    Matrix<3> inertia{};
    Vec3 spin;
    for (std::size_t n = 0; n < moved.size(); ++n) {
        const Vec3 r = Minus(mesh_.nodes[n], middle);
        const auto v = Values(r);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                inertia[i][k] += ownMass_[n] * ((i == k ? Dot(r, r) : 0.0) - v[i] * v[k]);
            }
        }
        spin = Plus(spin, Times(Cross(r, moved[n]), ownMass_[n]));
    }
    const auto modes = EigenOf(inertia);
    Vec3 turn;
    for (std::size_t m = 0; m < 3; ++m) {
        const Vec3 axis{modes.vectors[m][0], modes.vectors[m][1], modes.vectors[m][2]};
        turn = Plus(turn, Times(axis, Dot(axis, spin) / modes.values[m]));
    }
    for (std::size_t n = 0; n < moved.size(); ++n) {
        moved[n] = Minus(moved[n], Plus(way, Cross(turn, Minus(mesh_.nodes[n], middle))));
    }
}

ImpactOutput Impact::Results() {
    auto& impact = out_.impact;
    impact.highestG = impact.force / (movingMass_ * kEarth);
    impact.energyBefore = 1.0e-3 * before_;
    impact.energyAfter = 1.0e-3 * Energy();
    for (const auto& e : elements_) {
        impact.bent += 1.0e-3 * e.bent;
    }
    const bool flies = floor_ && in_.deck.held.empty() && (in_.parts.size() == 1 || std::ranges::none_of(meets_, [](bool m) { return m; }));
    if (flies) {
        for (auto& f : frames_) {
            LeaveFlightOut(f.moved);
        }
    }
    ResultStep worst;
    worst.stress = AtNodes([](const Element& e) { return e.worst; });
    for (const auto& f : frames_) { // No moment may show more than the highest of all moments.
        for (std::size_t n = 0; n < worst.stress.size(); ++n) {
            if (VonMises(f.stress[n]) > VonMises(worst.stress[n])) {
                worst.stress[n] = f.stress[n];
            }
        }
    }
    worst.stretch = frames_.back().stretch;
    const auto hardest = std::ranges::min_element(frames_, {}, [&](const Frame& f) { return std::abs(1.0e3 * f.time - impact.atMs); });
    worst.displacement = hardest->moved;
    out_.steps.push_back(std::move(worst));
    for (auto& f : frames_) {
        ResultStep step;
        step.value = 1.0e3 * f.time;
        step.displacement = std::move(f.moved);
        step.stress = std::move(f.stress);
        step.stretch = std::move(f.stretch);
        out_.steps.push_back(std::move(step));
    }
    if (!impact.finished) {
        out_.warnings.push_back(in_.enough && in_.enough->load() ? "You stopped the calculation early. What happens later is missing"
                                                                          : "The parts still moved toward each other when the calculation stopped. Set a longer time in Edit Study to go on");
    }
    return std::move(out_);
}

} // namespace spark3d::simulation::impacts
