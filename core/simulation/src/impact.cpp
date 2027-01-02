#include "impact.hpp"

#include "impact_parts.hpp"
#include "in_parallel.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

// Impacts, by steps of time that are shorter than a sound wave needs to cross the smallest element.
// Each step only needs the forces at the nodes, so there are no equations to solve, and the time that
// it takes grows no faster than the number of elements.
namespace spark3d::simulation::impacts {

namespace {

constexpr double kKgM3ToTonMm3 = 1.0e-12;
constexpr double kStepShare = 0.8;        // Of the longest step that stays stable
constexpr double kMostAddedMass = 0.01;   // What the smallest elements may get, so that the steps can be longer
constexpr double kDamping = 0.06;         // Of waves that are as short as an element
constexpr double kUnknownHardening = 0.001;
constexpr double kQuiet = 0.25;           // Parts are apart when they do not touch for this share of the time before
constexpr double kMostCrossings = 1500.0; // Times that a sound wave can go through the part before the study gives up
constexpr std::size_t kFrames = 48;       // The most moments that are kept, before every other one is dropped
constexpr std::size_t kCurve = 800;       // The same for the force
constexpr int kStressEvery = 8;           // Steps between two looks at the highest stress
constexpr const char* kUnstable = "The calculation of the impact did not stay stable. Another element size often helps";

Law LawOf(const Material& m) {
    Law law;
    law.shear = m.youngMPa / (2.0 * (1.0 + m.poisson));
    law.bulk = m.youngMPa / (3.0 * (1.0 - 2.0 * m.poisson));
    law.density = m.densityKgM3 * kKgM3ToTonMm3;
    law.sound = std::sqrt((law.bulk + 4.0 / 3.0 * law.shear) / law.density);
    law.yield = m.yieldMPa;
    const double even = std::min(0.5 * m.breakStretch, 0.25); // As in studies of stress
    const double stress = m.breakMPa * (1.0 + even);
    if (even > 0.0 && stress > m.yieldMPa) {
        law.hardening = (stress - m.yieldMPa) / std::log1p(even);
        law.most = stress;
    } else {
        law.hardening = kUnknownHardening * m.youngMPa;
        law.most = std::numeric_limits<double>::max();
    }
    return law;
}

/// Corners are lighter than the middles of edges, in the shares of the consistent mass.
constexpr double kCornerMass = 1.0 / 36.0;

constexpr double kMiddleMass = 4.0 / 27.0;

constexpr double MassShare(std::size_t node) { return node < 4 ? kCornerMass : kMiddleMass; }

Gradient GradientOf(const std::array<Vec3, 10>& slope, const std::array<Vec3, 10>& values) {
    Gradient g;
    for (std::size_t n = 0; n < 10; ++n) {
        g.x = Plus(g.x, Times(slope[n], values[n].x));
        g.y = Plus(g.y, Times(slope[n], values[n].y));
        g.z = Plus(g.z, Times(slope[n], values[n].z));
    }
    return g;
}

} // namespace

kernel::Result<ImpactOutput> Impact::Run() {
    using Out = kernel::Result<ImpactOutput>;
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        laws_.push_back(LawOf(MaterialOf(study_, p)));
    }
    FindSurface();
    FindMoving();
    if (auto reason = MoveTogether(); !reason.empty()) {
        return Out::Failure(std::move(reason));
    }
    PrepareElements();
    ChooseStep();
    PrepareNodes();
    if (auto reason = Follow(); !reason.empty() || Cancelled()) {
        return Out::Failure(Cancelled() ? std::string{} : reason);
    }
    return Out::Success(Results());
}

std::size_t Impact::PartOfNode(int node) const {
    std::size_t p = 0;
    while (p + 1 < in_.parts.size() && static_cast<std::size_t>(node) >= in_.parts[p].nodes.end) {
        ++p;
    }
    return p;
}

void Impact::PrepareElements() {
    elements_.resize(mesh_.elements.size());
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        for (std::size_t e = in_.parts[p].elements.begin; e < in_.parts[p].elements.end; ++e) {
            elements_[e].law = &laws_[p];
        }
    }
    ForAll<kSome>(elements_.size(), [this](std::size_t e) {
        auto& element = elements_[e];
        const auto& nodes = mesh_.elements[e];
        double volume = 0.0;
        for (std::size_t p = 0; p < 4; ++p) {
            std::array<double, 4> l{kFar, kFar, kFar, kFar};
            l[p] = kNear;
            double slope[10][4]{};
            for (std::size_t i = 0; i < 4; ++i) {
                slope[i][i] = 4.0 * l[i] - 1.0;
            }
            for (std::size_t i = 0; i < 6; ++i) {
                slope[4 + i][kEnds[i][0]] = 4.0 * l[kEnds[i][1]];
                slope[4 + i][kEnds[i][1]] = 4.0 * l[kEnds[i][0]];
            }
            Vec3 d[3];
            for (std::size_t n = 0; n < 10; ++n) {
                for (std::size_t k = 0; k < 3; ++k) {
                    d[k] = Plus(d[k], Times(mesh_.nodes[Index(nodes[n])], slope[n][k + 1] - slope[n][0]));
                }
            }
            const double six = Dot(Cross(d[0], d[1]), d[2]);
            const Vec3 back[3] = {Times(Cross(d[1], d[2]), 1.0 / six), Times(Cross(d[2], d[0]), 1.0 / six), Times(Cross(d[0], d[1]), 1.0 / six)};
            auto& point = element.points[p];
            for (std::size_t n = 0; n < 10; ++n) {
                for (std::size_t k = 0; k < 3; ++k) {
                    point.slope[n] = Plus(point.slope[n], Times(back[k], slope[n][k + 1] - slope[n][0]));
                }
            }
            point.volume = std::abs(six) / 24.0;
            volume += point.volume;
        }
        element.mass = volume * element.law->density;
        element.crushed = !(volume > 0.0);
    });
}

double Impact::LongestStep(const Element& e) {
    std::array<Vec3, 10> x;
    for (std::size_t n = 0; n < 10; ++n) { // Anything that is no movement as a whole
        const double s = static_cast<double>(n);
        x[n] = {std::sin(3.1 * s + 0.3), std::sin(5.3 * s + 1.1), std::sin(7.7 * s + 2.3)};
    }
    double fastest = 0.0;
    for (int round = 0; round < 24; ++round) {
        double length = 0.0;
        for (std::size_t n = 0; n < 10; ++n) {
            length += MassShare(n) * e.mass * Dot(x[n], x[n]);
        }
        const double scale = 1.0 / std::sqrt(length);
        for (auto& v : x) {
            v = Times(v, scale);
        }
        std::array<Vec3, 10> force;
        for (const auto& p : e.points) {
            const auto g = GradientOf(p.slope, x);
            const double sum = (e.law->bulk - 2.0 / 3.0 * e.law->shear) * (g.x.x + g.y.y + g.z.z);
            const double s = e.law->shear;
            const Stress t{sum + 2 * s * g.x.x, sum + 2 * s * g.y.y, sum + 2 * s * g.z.z, s * (g.x.y + g.y.x), s * (g.y.z + g.z.y), s * (g.z.x + g.x.z)};
            AddForce(force, p.slope, t, p.volume);
        }
        double value = 0.0;
        for (std::size_t n = 0; n < 10; ++n) {
            value += Dot(x[n], force[n]);
            x[n] = Times(force[n], 1.0 / (MassShare(n) * e.mass));
        }
        fastest = std::max(fastest, value);
    }
    return 2.0 / std::sqrt(1.05 * fastest);
}

void Impact::AddForce(std::array<Vec3, 10>& force, const std::array<Vec3, 10>& slope, const Stress& s, double volume) {
    for (std::size_t n = 0; n < 10; ++n) {
        const Vec3& d = slope[n];
        force[n].x += volume * (s[0] * d.x + s[3] * d.y + s[5] * d.z);
        force[n].y += volume * (s[3] * d.x + s[1] * d.y + s[4] * d.z);
        force[n].z += volume * (s[5] * d.x + s[4] * d.y + s[2] * d.z);
    }
}

void Impact::ChooseStep() {
    std::vector<double> longest(elements_.size());
    ForAll<kSome>(elements_.size(), [&](std::size_t e) {
        longest[e] = elements_[e].crushed ? std::numeric_limits<double>::max() : LongestStep(elements_[e]);
        elements_[e].size = elements_[e].law->sound * longest[e];
    });
    double mass = 0.0;
    for (const auto& e : elements_) {
        mass += e.mass;
    }
    const auto added = [&](double step) {
        double sum = 0.0;
        for (std::size_t e = 0; e < elements_.size(); ++e) {
            sum += longest[e] < step ? elements_[e].mass * (std::pow(step / longest[e], 2) - 1.0) : 0.0;
        }
        return sum;
    };
    double low = std::ranges::min(longest);
    double high = std::ranges::max(longest, {}, [](double l) { return l < std::numeric_limits<double>::max() ? l : 0.0; });
    for (int i = 0; i < 50; ++i) {
        const double middle = 0.5 * (low + high);
        (added(middle) <= kMostAddedMass * mass ? low : high) = middle;
    }
    for (std::size_t e = 0; e < elements_.size(); ++e) {
        elements_[e].mass *= std::max(1.0, std::pow(low / longest[e], 2));
    }
    // The damping makes the fastest vibrations unstable a little earlier.
    step_ = kStepShare * low * (std::sqrt(1.0 + kDamping * kDamping) - kDamping);
}

void Impact::PrepareNodes() {
    const std::size_t count = mesh_.nodes.size();
    mass_.assign(count, 0.0);
    firstOf_.assign(count + 1, 0);
    for (std::size_t e = 0; e < elements_.size(); ++e) {
        for (std::size_t n = 0; n < 10; ++n) {
            const auto node = Index(mesh_.elements[e][n]);
            mass_[node] += MassShare(n) * elements_[e].mass;
            ++firstOf_[node + 1];
        }
    }
    std::partial_sum(firstOf_.begin(), firstOf_.end(), firstOf_.begin());
    around_.resize(firstOf_.back());
    auto next = firstOf_;
    for (std::size_t e = 0; e < elements_.size(); ++e) {
        for (std::size_t n = 0; n < 10; ++n) {
            around_[next[Index(mesh_.elements[e][n])]++] = {static_cast<std::uint32_t>(e), static_cast<std::uint32_t>(n)};
        }
    }
    // Nodes that follow others hand their mass on, as they do with their forces.
    ownMass_ = mass_;
    for (const auto& tie : in_.deck.ties) {
        double sum = 0.0;
        for (const auto& term : tie.terms) {
            sum += std::abs(term.factor);
        }
        for (const auto& term : tie.terms) {
            // Three ties of a glued node hand on a third each.
            mass_[Index(term.node)] += mass_[Index(tie.node)] * std::abs(term.factor) / sum / 3.0 * (TiesOf(tie) == 1 ? 3.0 : 1.0);
        }
    }
    moved_.assign(count, {});
    speeds_.assign(count, {});
    force_.assign(count, {});
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        for (std::size_t n = in_.parts[p].nodes.begin; n < in_.parts[p].nodes.end; ++n) {
            speeds_[n] = moves_[p] ? Times(way_, speed_) : Vec3{};
            movingMass_ += moves_[p] ? ownMass_[n] : 0.0;
        }
    }
    before_ = Energy();
    overlap_.assign(count, 0.0);
}

std::size_t Impact::TiesOf(const Deck::Tie& tie) {
    if (tieCount_.empty()) {
        for (const auto& t : in_.deck.ties) {
            ++tieCount_[t.node];
        }
    }
    return tieCount_[tie.node];
}

double Impact::Energy() const {
    double sum = 0.0;
    for (std::size_t n = 0; n < speeds_.size(); ++n) {
        sum += 0.5 * ownMass_[n] * Dot(speeds_[n], speeds_[n]);
    }
    return sum;
}

void Impact::StretchElements() {
    ForAll<kSome>(elements_.size(), [this](std::size_t e) {
        auto& element = elements_[e];
        element.force.fill({});
        if (element.crushed) {
            return;
        }
        std::array<Vec3, 10> moved;
        std::array<Vec3, 10> speed;
        for (std::size_t n = 0; n < 10; ++n) {
            moved[n] = moved_[Index(mesh_.elements[e][n])];
            speed[n] = speeds_[Index(mesh_.elements[e][n])];
        }
        const Law& law = *element.law;
        for (auto& p : element.points) {
            // From places at the start to places now
            auto f = GradientOf(p.slope, moved);
            f.x.x += 1.0;
            f.y.y += 1.0;
            f.z.z += 1.0;
            const double volume = Dot(Cross(f.x, f.y), f.z);
            if (!(volume > 0.02)) {
                element.crushed = true;
                return;
            }
            const Vec3 back[3] = {Times(Cross(f.y, f.z), 1.0 / volume), Times(Cross(f.z, f.x), 1.0 / volume), Times(Cross(f.x, f.y), 1.0 / volume)};
            std::array<Vec3, 10> slope;
            for (std::size_t n = 0; n < 10; ++n) {
                const Vec3& s = p.slope[n];
                slope[n] = {Dot(s, back[0]), Dot(s, back[1]), Dot(s, back[2])};
            }
            const auto g = GradientOf(slope, speed);
            element.bent += Stretch(p, law, g) * p.volume * volume;
            auto stress = p.stress;
            const double sum = g.x.x + g.y.y + g.z.z;
            const double damping = kDamping * law.density * law.sound * element.size * sum;
            for (std::size_t i = 0; i < 3; ++i) {
                stress[i] += damping;
            }
            AddForce(element.force, slope, stress, p.volume * volume);
        }
        if (count_ % kStressEvery == 0) {
            double most = 0.0;
            for (const auto& p : element.points) {
                most = std::max(most, VonMises(p.stress));
            }
            if (most > element.highest) {
                element.highest = most;
                for (std::size_t i = 0; i < 4; ++i) {
                    element.worst[i] = element.points[i].stress;
                }
            }
        }
    });
}

double Impact::Stretch(Point& p, const Law& law, const Gradient& g) const {
    const double sum = g.x.x + g.y.y + g.z.z;
    const double xy = 0.5 * (g.x.y - g.y.x); // Turning
    const double yz = 0.5 * (g.y.z - g.z.y);
    const double zx = 0.5 * (g.z.x - g.x.z);
    const auto s = p.stress;
    // The stress turns with the material: W s - s W
    const Stress turn{2.0 * (xy * s[3] - zx * s[5]),
                      2.0 * (yz * s[4] - xy * s[3]),
                      2.0 * (zx * s[5] - yz * s[4]),
                      xy * (s[1] - s[0]) - zx * s[4] + yz * s[5],
                      yz * (s[2] - s[1]) - xy * s[5] + zx * s[3],
                      zx * (s[0] - s[2]) - yz * s[3] + xy * s[4]};
    const double same = (law.bulk - 2.0 / 3.0 * law.shear) * sum;
    const double two = 2.0 * law.shear;
    const Stress rate{same + two * g.x.x,
                      same + two * g.y.y,
                      same + two * g.z.z,
                      law.shear * (g.x.y + g.y.x),
                      law.shear * (g.y.z + g.z.y),
                      law.shear * (g.z.x + g.x.z)};
    for (std::size_t i = 0; i < 6; ++i) {
        p.stress[i] += step_ * (rate[i] + turn[i]);
    }
    if (!(law.yield > 0.0)) {
        return 0.0;
    }
    const double strength = std::min(law.yield + law.hardening * p.stretch, law.most);
    const double trial = VonMises(p.stress);
    if (trial <= strength) {
        return 0.0;
    }
    const double hardening = strength < law.most ? law.hardening : 0.0;
    const double more = (trial - strength) / (3.0 * law.shear + hardening);
    const double now = strength + hardening * more;
    const double mean = (p.stress[0] + p.stress[1] + p.stress[2]) / 3.0;
    for (std::size_t i = 0; i < 6; ++i) {
        const double m = i < 3 ? mean : 0.0;
        p.stress[i] = m + (p.stress[i] - m) * now / trial;
    }
    p.stretch += more;
    return now * more;
}

void Impact::Step() {
    StretchElements();
    ForAll(force_.size(), [this](std::size_t n) {
        Vec3 sum;
        for (std::size_t i = firstOf_[n]; i < firstOf_[n + 1]; ++i) {
            sum = Minus(sum, elements_[around_[i].first].force[around_[i].second]);
        }
        force_[n] = sum;
    });
    touch_ = {};
    if (floor_) {
        HitFloor();
    }
    if (in_.parts.size() > 1) {
        HitParts();
    }
    for (const auto& tie : in_.deck.ties) {
        auto& own = force_[Index(tie.node)];
        const double f = Dot(own, tie.direction);
        own = Minus(own, Times(tie.direction, f));
        for (const auto& term : tie.terms) {
            auto& other = force_[Index(term.node)];
            (term.axis == 0 ? other.x : term.axis == 1 ? other.y
                                                       : other.z) += f * term.factor;
        }
    }
    ForAll(force_.size(), [this](std::size_t n) { speeds_[n] = Plus(speeds_[n], Times(force_[n], step_ / mass_[n])); });
    for (const auto& held : in_.deck.held) {
        auto& v = speeds_[Index(held.node)];
        for (const auto& d : held.directions) {
            const double along = Dot(v, d);
            v = Minus(v, Times(d, along));
            if (stopped_) { // The supports brake the parts.
                touch_ = Minus(touch_, Times(d, along * mass_[Index(held.node)] / step_));
            }
        }
    }
    for (auto tie = in_.deck.ties.rbegin(); tie != in_.deck.ties.rend(); ++tie) {
        double wanted = 0.0;
        for (const auto& term : tie->terms) {
            wanted += term.factor * Values(speeds_[Index(term.node)])[static_cast<std::size_t>(term.axis)];
        }
        auto& v = speeds_[Index(tie->node)];
        v = Plus(v, Times(tie->direction, wanted - Dot(v, tie->direction)));
    }
    ForAll(moved_.size(), [this](std::size_t n) { moved_[n] = Plus(moved_[n], Times(speeds_[n], step_)); });
}

bool Impact::FlyApart() const {
    double mass[2]{};
    double pace[2]{}; // Along the way, times the mass
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        const std::size_t side = moves_[p] ? 0 : 1;
        for (std::size_t n = in_.parts[p].nodes.begin; n < in_.parts[p].nodes.end; ++n) {
            mass[side] += ownMass_[n];
            pace[side] += ownMass_[n] * Dot(speeds_[n], way_);
        }
    }
    const bool held = std::ranges::any_of(in_.deck.held, [this](const auto& h) { return !moves_[PartOfNode(h.node)]; });
    const double other = held || !(mass[1] > 0.0) ? 0.0 : pace[1] / mass[1];
    return pace[0] / mass[0] < other;
}

void Impact::Record(double& curveFrom, double& curveEvery, double& pushed, ImpactResult& impact, double& peakAt,
                    double& nextFrame, double& frameEvery) {
    if (time_ - curveFrom >= curveEvery) {
        const double mean = pushed / (time_ - curveFrom);
        if (mean > impact.force) {
            impact.force = mean;
            peakAt = 0.5 * (time_ + curveFrom);
        }
        impact.curve.push_back({1.0e3 * 0.5 * (time_ + curveFrom), mean});
        curveFrom = time_;
        pushed = 0.0;
        if (impact.curve.size() >= kCurve) {
            std::vector<std::array<double, 2>> half;
            for (std::size_t i = 0; i + 1 < impact.curve.size(); i += 2) {
                half.push_back({0.5 * (impact.curve[i][0] + impact.curve[i + 1][0]), 0.5 * (impact.curve[i][1] + impact.curve[i + 1][1])});
            }
            impact.curve = std::move(half);
            curveEvery *= 2.0;
        }
    }
    if (time_ >= nextFrame) {
        Keep();
        if (frames_.size() >= kFrames) {
            std::vector<Frame> half;
            for (std::size_t i = 1; i < frames_.size(); i += 2) {
                half.push_back(std::move(frames_[i]));
            }
            frames_ = std::move(half);
            frameEvery *= 2.0;
        }
        nextFrame = time_ + frameEvery;
    }
}

std::string Impact::Follow() {
    stopped_ = !floor_ && std::ranges::all_of(moves_, [](bool m) { return m; });
    Vec3 low{1.0e300, 1.0e300, 1.0e300};
    Vec3 high{-1.0e300, -1.0e300, -1.0e300};
    for (const auto& p : mesh_.nodes) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const double slowest = std::ranges::min(laws_, {}, &Law::sound).sound;
    const double crossing = Length(Minus(high, low)) / slowest;
    const double wanted = study_.impactMs * 1.0e-3;
    const double most = wanted > 0.0 ? wanted : kMostCrossings * crossing;
    double frameEvery = crossing / 8.0;
    double curveEvery = std::max(crossing / 12.0, 8.0 * step_); // Shorter peaks come from the elements, not from the part
    double nextFrame = 0.0;
    double curveFrom = 0.0;
    double pushed = 0.0; // Force times time since curveFrom
    double first = -1.0;
    double last = 0.0;
    double peakAt = 0.0;
    auto& impact = out_.impact;
    while (true) {
        Step();
        time_ += step_;
        ++count_;
        if (unstable_) {
            return kUnstable;
        }
        const double force = Length(touch_);
        pushed += force * step_;
        if (force > 0.0) {
            first = first < 0.0 ? time_ - step_ : first;
            last = time_;
        }
        Record(curveFrom, curveEvery, pushed, impact, peakAt, nextFrame, frameEvery);
        if (count_ % 64 == 0) {
            if (Cancelled()) {
                return {};
            }
            if (in_.onTime) {
                in_.onTime(static_cast<int>(std::min(1.0e6 * time_, 2.0e9)));
            }
            double fastest = 0.0;
            for (const auto& v : speeds_) {
                fastest = std::max(fastest, Dot(v, v));
            }
            if (!std::isfinite(fastest) || std::sqrt(fastest) > 50.0 * std::max(speed_, 1.0e4)) {
                return kUnstable;
            }
            if (std::ranges::any_of(elements_, &Element::crushed)) {
                return "The part is crushed so much that the elements fold over. The calculation cannot follow that";
            }
        }
        if (in_.enough && in_.enough->load()) {
            impact.finished = false;
            break;
        }
        if (time_ >= most) {
            impact.finished = wanted > 0.0;
            break;
        }
        if (wanted > 0.0) {
            continue;
        }
        if (stopped_ ? time_ > std::max(4.0 * peakAt, 6.0 * crossing) && time_ > 40.0 * step_
                     : first >= 0.0 && time_ - last > std::max(kQuiet * (last - first), crossing) && FlyApart()) {
            break;
        }
        if (first < 0.0 && time_ > 20.0 * crossing) {
            return "The parts do not hit each other";
        }
    }
    if (frames_.empty() || frames_.back().time < time_ - 0.5 * frameEvery) {
        Keep();
    }
    impact.atMs = 1.0e3 * peakAt;
    impact.lastsMs = 1.0e3 * (last - std::max(first, 0.0));
    impact.calculatedMs = 1.0e3 * time_;
    return {};
}

} // namespace spark3d::simulation::impacts

namespace spark3d::simulation {

using namespace impacts;
using meshing::VolumeMesh;

kernel::Result<ImpactOutput> FollowImpact(const ImpactInput& input, VolumeMesh& mesh) {
    return Impact(input, mesh).Run();
}

} // namespace spark3d::simulation
