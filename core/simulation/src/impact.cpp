// Impacts, by steps of time that are shorter than a sound wave needs to cross the smallest element.
// Each step only needs the forces at the nodes, so there are no equations to solve, and the time that
// it takes grows no faster than the number of elements.
#include "impact.hpp"

#include "in_parallel.hpp"
#include "integrate.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;

constexpr double kMmPerM = 1000.0;
constexpr double kKgM3ToTonMm3 = 1.0e-12;
constexpr double kEarth = 9810.0;         // mm/s2
constexpr double kStepShare = 0.8;        // Of the longest step that stays stable
constexpr double kMostAddedMass = 0.01;   // What the smallest elements may get, so that the steps can be longer
constexpr double kContact = 0.2;          // Stiffness of contacts, compared with the stiffest that a step allows
constexpr double kDamping = 0.06;         // Of waves that are as short as an element
constexpr double kUnknownHardening = 0.001;
constexpr double kStick = 0.2;            // How fast friction stops a node, per step
constexpr double kQuiet = 0.25;           // Parts are apart when they do not touch for this share of the time before
constexpr double kMostCrossings = 1500.0; // Times that a sound wave can go through the part before the study gives up
constexpr std::size_t kFrames = 48;       // The most moments that are kept, before every other one is dropped
constexpr std::size_t kCurve = 800;       // The same for the force
constexpr int kStressEvery = 8;           // Steps between two looks at the highest stress
constexpr double kMostNear = 100.0;       // Boxes of the space that a triangle reaches into, on average
constexpr std::size_t kSome = 128;        // Elements that a thread takes at a time

constexpr const char* kUnstable = "The calculation of the impact did not stay stable. Another element size often helps";

constexpr std::array<std::array<std::size_t, 2>, 6> kEnds{{{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}}};
constexpr double kNear = 0.585410196624969;
constexpr double kFar = 0.138196601125011;

/// How the material answers to being stretched.
struct Law {
    double shear = 0.0;
    double bulk = 0.0;
    double density = 0.0; // t/mm3
    double sound = 0.0;   // mm/s
    double yield = 0.0;   // 0 when it never yields
    double hardening = 0.0;
    double most = 0.0; // The highest stress that hardening leads to
};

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

/// A place in an element at which stress is calculated.
struct Point {
    std::array<Vec3, 10> slope; // How much each node counts, for a step along each axis at the start
    double volume = 0.0;
    Stress stress{};
    double stretch = 0.0; // For good
};

struct Element {
    std::array<Point, 4> points;
    const Law* law = nullptr;
    double mass = 0.0;
    double size = 0.0;
    std::array<Vec3, 10> force;
    std::array<Stress, 4> worst{}; // At the time of the highest stress in this element
    double highest = 0.0;
    double bent = 0.0; // Energy
    bool crushed = false;
};

/// Corners are lighter than the middles of edges, in the shares of the consistent mass.
constexpr double kCornerMass = 1.0 / 36.0;
constexpr double kMiddleMass = 4.0 / 27.0;
constexpr double MassShare(std::size_t node) { return node < 4 ? kCornerMass : kMiddleMass; }

struct Gradient {
    Vec3 x, y, z; // How the x, y and z of something change, for a step along each axis
};

Gradient GradientOf(const std::array<Vec3, 10>& slope, const std::array<Vec3, 10>& values) {
    Gradient g;
    for (std::size_t n = 0; n < 10; ++n) {
        g.x = Plus(g.x, Times(slope[n], values[n].x));
        g.y = Plus(g.y, Times(slope[n], values[n].y));
        g.z = Plus(g.z, Times(slope[n], values[n].z));
    }
    return g;
}

class Impact {
public:
    Impact(const ImpactInput& input, VolumeMesh& mesh) : in_(input), study_(input.study), mesh_(mesh) {}

    kernel::Result<ImpactOutput> Run() {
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

private:
    struct Triangle {
        std::array<int, 3> nodes{};
        std::size_t part = 0;
    };
    struct Near {
        int node = 0;
        std::vector<std::size_t> triangles;
        double friction = 0.0;
    };
    struct Frame {
        double time = 0.0;
        std::vector<Vec3> moved;
        std::vector<Stress> stress;
        std::vector<double> stretch;
    };

    [[nodiscard]] bool Cancelled() const { return in_.cancel && in_.cancel->load(); }
    [[nodiscard]] std::size_t PartOfNode(int node) const {
        std::size_t p = 0;
        while (p + 1 < in_.parts.size() && static_cast<std::size_t>(node) >= in_.parts[p].nodes.end) {
            ++p;
        }
        return p;
    }
    static std::size_t Index(int node) { return static_cast<std::size_t>(node); }

    /// The triangles on the outside, cut into flat ones, and their nodes.
    void FindSurface() {
        std::vector<bool> seen(mesh_.nodes.size(), false);
        for (std::size_t p = 0; p < in_.parts.size(); ++p) {
            for (std::size_t f = in_.parts[p].faces.begin; f < in_.parts[p].faces.end; ++f) {
                for (const auto& t : mesh_.faces[f].triangles) {
                    for (const auto& c : {std::array{0, 3, 5}, std::array{3, 1, 4}, std::array{5, 4, 2}, std::array{3, 4, 5}}) {
                        triangles_.push_back({{t[Index(c[0])], t[Index(c[1])], t[Index(c[2])]}, p});
                    }
                    for (const int n : t) {
                        if (!seen[Index(n)]) {
                            seen[Index(n)] = true;
                            surface_.push_back(n);
                        }
                    }
                }
            }
        }
    }

    /// The parts that have the speed, with everything that is fixed to them.
    void FindMoving() {
        const auto& loads = study_.loads;
        const auto speed = std::ranges::find_if(loads, [](const Load& l) { return l.kind == LoadKind::Speed; });
        way_ = Unit(speed->direction);
        speed_ = std::abs(speed->magnitude) * kMmPerM;
        way_ = Times(way_, speed->magnitude < 0.0 ? -1.0 : 1.0);
        floor_ = speed->hitsFloor;
        friction_ = speed->friction;
        moves_.assign(in_.parts.size(), false);
        for (std::size_t p = 0; p < in_.parts.size(); ++p) {
            moves_[p] = floor_ || speed->bodyId.empty() || in_.parts[p].bodyId == speed->bodyId;
        }
        for (std::size_t round = 0; round < in_.parts.size(); ++round) {
            for (const auto& pair : in_.deck.pairs) {
                if (!pair.solved && pair.kind != ContactKind::None && moves_[pair.follower] != moves_[pair.leader]) {
                    moves_[pair.follower] = moves_[pair.leader] = true;
                }
            }
        }
    }

    [[nodiscard]] bool Meet(std::size_t a, std::size_t b) const {
        if (a == b || ContactBetween(study_, a, b).kind == ContactKind::None) {
            return false;
        }
        return std::ranges::none_of(in_.deck.pairs, [&](const Deck::Pair& p) {
            return !p.solved && ((p.follower == a && p.leader == b) || (p.follower == b && p.leader == a));
        });
    }

    /// Puts the floor under the parts, or moves the parts that have the speed to those that they hit.
    std::string MoveTogether() {
        if (floor_) {
            level_ = std::numeric_limits<double>::lowest();
            for (const int n : surface_) {
                level_ = std::max(level_, Dot(mesh_.nodes[Index(n)], way_));
            }
            return {};
        }
        const bool all = std::ranges::all_of(moves_, [](bool m) { return m; });
        if (all) {
            if (in_.deck.held.empty()) {
                return "Nothing is in the way of the part. Let it hit a floor, hold some of its faces, or add the part that it hits to the study";
            }
            return {}; // The supports stop the part.
        }
        double gap = std::numeric_limits<double>::max();
        const auto look = [&](bool movingNodes) {
            const Vec3 d = movingNodes ? way_ : Times(way_, -1.0);
            // Seen along the way, so that a node only looks at triangles around it
            const Vec3 u = Unit(std::abs(d.x) < 0.7 ? Cross(d, {1, 0, 0}) : Cross(d, {0, 1, 0}));
            const Vec3 v = Cross(d, u);
            std::vector<double> best(surface_.size(), std::numeric_limits<double>::max());
            struct Flat {
                std::array<std::array<double, 3>, 3> at;
                std::array<double, 4> box;
            };
            std::vector<Flat> flats;
            std::vector<std::size_t> parts;
            for (const auto& t : triangles_) {
                if (moves_[t.part] == movingNodes) {
                    continue;
                }
                Flat flat{};
                flat.box = {1.0e300, -1.0e300, 1.0e300, -1.0e300};
                for (std::size_t c = 0; c < 3; ++c) {
                    const Vec3& p = mesh_.nodes[Index(t.nodes[c])];
                    flat.at[c] = {Dot(p, u), Dot(p, v), Dot(p, d)};
                    flat.box = {std::min(flat.box[0], flat.at[c][0]), std::max(flat.box[1], flat.at[c][0]), std::min(flat.box[2], flat.at[c][1]),
                                std::max(flat.box[3], flat.at[c][1])};
                }
                flats.push_back(flat);
                parts.push_back(t.part);
            }
            ForAll<16>(surface_.size(), [&](std::size_t i) {
                const std::size_t part = PartOfNode(surface_[i]);
                if (moves_[part] != movingNodes) {
                    return;
                }
                const Vec3& p = mesh_.nodes[Index(surface_[i])];
                const double x = Dot(p, u);
                const double y = Dot(p, v);
                const double z = Dot(p, d);
                for (std::size_t k = 0; k < flats.size(); ++k) {
                    const auto& f = flats[k];
                    if (x < f.box[0] || x > f.box[1] || y < f.box[2] || y > f.box[3] || !Meet(part, parts[k])) {
                        continue;
                    }
                    const auto& [a, b, c] = f.at;
                    const double area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                    if (area == 0.0) {
                        continue;
                    }
                    const double s = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / area;
                    const double t = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / area;
                    const double off = a[2] + s * (b[2] - a[2]) + t * (c[2] - a[2]) - z;
                    if (s >= 0.0 && t >= 0.0 && s + t <= 1.0 && off > -kOverlap) {
                        best[i] = std::min(best[i], std::max(off, 0.0));
                    }
                }
            });
            for (const double b : best) {
                gap = std::min(gap, b);
            }
        };
        look(true);
        look(false);
        if (gap == std::numeric_limits<double>::max()) {
            return "The moving part does not hit anything on its way. Turn the direction around, or let it hit a floor";
        }
        for (std::size_t p = 0; p < in_.parts.size(); ++p) {
            for (std::size_t n = in_.parts[p].nodes.begin; moves_[p] && n < in_.parts[p].nodes.end; ++n) {
                mesh_.nodes[n] = Plus(mesh_.nodes[n], Times(way_, gap));
            }
        }
        return {};
    }

    void PrepareElements() {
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

    /// The longest step for one element: half of its fastest vibration, found by letting it swing.
    [[nodiscard]] static double LongestStep(const Element& e) {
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

    static void AddForce(std::array<Vec3, 10>& force, const std::array<Vec3, 10>& slope, const Stress& s, double volume) {
        for (std::size_t n = 0; n < 10; ++n) {
            const Vec3& d = slope[n];
            force[n].x += volume * (s[0] * d.x + s[3] * d.y + s[5] * d.z);
            force[n].y += volume * (s[3] * d.x + s[1] * d.y + s[4] * d.z);
            force[n].z += volume * (s[5] * d.x + s[4] * d.y + s[2] * d.z);
        }
    }

    /// A few slivers would set the pace for everything. They get a little more mass.
    void ChooseStep() {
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

    void PrepareNodes() {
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

    [[nodiscard]] std::size_t TiesOf(const Deck::Tie& tie) {
        if (tieCount_.empty()) {
            for (const auto& t : in_.deck.ties) {
                ++tieCount_[t.node];
            }
        }
        return tieCount_[tie.node];
    }

    /// In t mm2/s2, which are mJ
    [[nodiscard]] double Energy() const {
        double sum = 0.0;
        for (std::size_t n = 0; n < speeds_.size(); ++n) {
            sum += 0.5 * ownMass_[n] * Dot(speeds_[n], speeds_[n]);
        }
        return sum;
    }

    [[nodiscard]] Vec3 At(int node) const { return Plus(mesh_.nodes[Index(node)], moved_[Index(node)]); }

    // --- The forces inside the elements ---

    void StretchElements() {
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

    /// Lets the material at a place follow the movement for one step. Returns the energy per volume that
    /// goes into bending it for good.
    double Stretch(Point& p, const Law& law, const Gradient& g) const {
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

    // --- What touches ---

    void HitFloor() {
        for (const int n : surface_) {
            const double depth = Dot(At(n), way_) - level_;
            if (depth <= 0.0) {
                continue;
            }
            const double mass = mass_[Index(n)];
            const double press = kContact * mass / (step_ * step_) * depth;
            Vec3 along = Minus(speeds_[Index(n)], Times(way_, Dot(speeds_[Index(n)], way_)));
            const double stop = kStick * mass / step_ * Length(along);
            const double rub = std::min(friction_ * press, stop);
            const Vec3 f = Minus(Times(way_, -press), Times(Unit(along), rub));
            force_[Index(n)] = Plus(force_[Index(n)], f);
            touch_ = Plus(touch_, f);
        }
    }

    /// Lists the triangles around each node of the surface that belong to a part that it can hit.
    void FindNear() {
        const std::size_t count = in_.parts.size();
        if (meets_.empty()) {
            meets_.assign(count * count, false);
            for (std::size_t a = 0; a < count; ++a) {
                for (std::size_t b = 0; b < count; ++b) {
                    meets_[a * count + b] = Meet(a, b);
                }
            }
            double sum = 0.0;
            for (const auto& t : triangles_) {
                sum += Length(Minus(At(t.nodes[1]), At(t.nodes[0])));
            }
            margin_ = 0.7 * sum / static_cast<double>(std::max<std::size_t>(triangles_.size(), 1));
        }
        near_.clear();
        listed_ = moved_;
        if (std::ranges::none_of(meets_, [](bool m) { return m; })) {
            return;
        }
        const double size = 2.5 * margin_;
        const auto cell = [size](double x) { return static_cast<std::int64_t>(std::floor(x / size)); };
        const auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) {
            constexpr std::int64_t kRange = std::int64_t{1} << 20;
            return ((x + kRange / 2) * kRange + y + kRange / 2) * kRange + z + kRange / 2;
        };
        std::unordered_map<std::int64_t, std::vector<std::size_t>> cells;
        std::vector<std::array<Vec3, 2>> boxes(triangles_.size());
        double left = kMostNear * (static_cast<double>(triangles_.size()) + 1.0e4);
        for (std::size_t i = 0; i < triangles_.size(); ++i) {
            const auto& t = triangles_[i];
            const Vec3 a = At(t.nodes[0]);
            Vec3 low = a;
            Vec3 high = a;
            for (const int n : t.nodes) {
                const Vec3 p = At(n);
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            const Vec3 m{margin_, margin_, margin_};
            boxes[i] = {Minus(low, m), Plus(high, m)};
            const Vec3 span = Times(Minus(boxes[i][1], boxes[i][0]), 1.0 / size);
            left -= (span.x + 1.0) * (span.y + 1.0) * (span.z + 1.0);
            if (!(left > 0.0)) { // The triangles are torn apart, and would fill the memory.
                unstable_ = true;
                return;
            }
            for (auto x = cell(boxes[i][0].x); x <= cell(boxes[i][1].x); ++x) {
                for (auto y = cell(boxes[i][0].y); y <= cell(boxes[i][1].y); ++y) {
                    for (auto z = cell(boxes[i][0].z); z <= cell(boxes[i][1].z); ++z) {
                        cells[key(x, y, z)].push_back(i);
                    }
                }
            }
        }
        for (const int n : surface_) {
            const Vec3 p = At(n);
            const auto it = cells.find(key(cell(p.x), cell(p.y), cell(p.z)));
            if (it == cells.end()) {
                continue;
            }
            const std::size_t own = PartOfNode(n);
            Near entry{n, {}, 0.0};
            for (const auto i : it->second) {
                const auto& [low, high] = boxes[i];
                if (meets_[own * count + triangles_[i].part] && p.x >= low.x && p.y >= low.y && p.z >= low.z && p.x <= high.x && p.y <= high.y && p.z <= high.z) {
                    entry.triangles.push_back(i);
                }
            }
            if (!entry.triangles.empty()) {
                entry.friction = ContactBetween(study_, own, triangles_[entry.triangles.front()].part).friction;
                near_.push_back(std::move(entry));
            }
        }
    }

    struct Touch {
        double depth = 0.0;
        Vec3 normal;
        std::size_t triangle = 0;
        std::array<double, 3> share{};
    };

    /// The shares of the corners at the place of a triangle that is closest to a point.
    static std::array<double, 3> Closest(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& p) {
        const Vec3 ab = Minus(b, a);
        const Vec3 ac = Minus(c, a);
        const auto edge = [&p](const Vec3& from, const Vec3& to) {
            const Vec3 d = Minus(to, from);
            return std::clamp(Dot(Minus(p, from), d) / std::max(Dot(d, d), 1.0e-300), 0.0, 1.0);
        };
        const Vec3 n = Cross(ab, ac);
        const double nn = std::max(Dot(n, n), 1.0e-300);
        const Vec3 ap = Minus(p, a);
        const double v = Dot(Cross(ap, ac), n) / nn;
        const double w = Dot(Cross(ab, ap), n) / nn;
        if (v >= 0.0 && w >= 0.0 && v + w <= 1.0) {
            return {1.0 - v - w, v, w};
        }
        const double s = edge(a, b);
        const double t = edge(b, c);
        const double u = edge(c, a);
        const std::array<std::array<double, 3>, 3> tries{{{1.0 - s, s, 0.0}, {0.0, 1.0 - t, t}, {u, 0.0, 1.0 - u}}};
        return *std::ranges::min_element(tries, {}, [&](const auto& l) {
            const Vec3 off = Minus(p, Plus(Plus(Times(a, l[0]), Times(b, l[1])), Times(c, l[2])));
            return Dot(off, off);
        });
    }

    [[nodiscard]] Touch TouchOf(const Near& entry) const {
        const Vec3 p = At(entry.node);
        double nearest = std::numeric_limits<double>::max();
        Touch out;
        Vec3 off;
        for (const auto i : entry.triangles) {
            const auto& t = triangles_[i];
            const Vec3 a = At(t.nodes[0]);
            const Vec3 b = At(t.nodes[1]);
            const Vec3 c = At(t.nodes[2]);
            const auto l = Closest(a, b, c, p);
            const Vec3 d = Minus(p, Plus(Plus(Times(a, l[0]), Times(b, l[1])), Times(c, l[2])));
            const double distance = Length(d);
            const Vec3 normal = Unit(Cross(Minus(b, a), Minus(c, a)));
            if (distance < nearest - 1.0e-9) {
                nearest = distance;
                out = {0.0, normal, i, l};
                off = d;
            } else if (distance < nearest + 1.0e-9) {
                out.normal = Plus(out.normal, normal); // On an edge, the surfaces on both sides count.
            }
        }
        out.normal = Unit(out.normal);
        out.depth = nearest < margin_ ? -Dot(off, out.normal) : 0.0;
        return out;
    }

    void HitParts() {
        if (count_ % 10 == 0) {
            double most = 0.0;
            for (const int n : surface_) {
                most = std::max(most, Length(Minus(moved_[Index(n)], listed_.empty() ? Vec3{} : listed_[Index(n)])));
            }
            if (listed_.empty() || most > 0.35 * margin_) {
                FindNear();
            }
        }
        touches_.resize(near_.size());
        ForAll<kSome>(near_.size(), [this](std::size_t i) { touches_[i] = TouchOf(near_[i]); });
        for (std::size_t i = 0; i < near_.size(); ++i) {
            const auto& t = touches_[i];
            const auto node = Index(near_[i].node);
            if (count_ == 0) {
                overlap_[node] = std::max(0.0, t.depth); // Curved surfaces that are divided into flat triangles overlap a little.
            }
            const double depth = t.depth - overlap_[node];
            if (depth <= 0.0) {
                overlap_[node] = std::clamp(t.depth, 0.0, overlap_[node]);
                continue;
            }
            const auto& triangle = triangles_[t.triangle];
            double light = 1.0 / mass_[node];
            Vec3 speed = speeds_[node];
            for (std::size_t k = 0; k < 3; ++k) {
                const auto other = Index(triangle.nodes[k]);
                light += t.share[k] * t.share[k] / mass_[other];
                speed = Minus(speed, Times(speeds_[other], t.share[k]));
            }
            // Each side counts half, because the nodes of the other part look for this one too.
            const double mass = 0.5 / light;
            const double press = kContact * mass / (step_ * step_) * depth;
            const Vec3 along = Minus(speed, Times(t.normal, Dot(speed, t.normal)));
            const double rub = std::min(near_[i].friction * press, kStick * mass / step_ * Length(along));
            const Vec3 f = Minus(Times(t.normal, press), Times(Unit(along), rub));
            force_[node] = Plus(force_[node], f);
            for (std::size_t k = 0; k < 3; ++k) {
                force_[Index(triangle.nodes[k])] = Minus(force_[Index(triangle.nodes[k])], Times(f, t.share[k]));
            }
            const bool own = moves_[PartOfNode(near_[i].node)];
            if (own != moves_[triangle.part]) {
                touch_ = Plus(touch_, Times(f, own ? 1.0 : -1.0));
            }
        }
    }

    // --- The steps ---

    void Step() {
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
                (term.axis == 0 ? other.x : term.axis == 1 ? other.y : other.z) += f * term.factor;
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

    /// False while the moving parts still follow what they hit, so that they will touch it again.
    [[nodiscard]] bool FlyApart() const {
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

    std::string Follow() {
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

    // --- Results ---

    /// The stress in the nodes, from the four places in each element in a straight line to its corners.
    template <typename Take>
    [[nodiscard]] std::vector<Stress> AtNodes(const Take& take) const {
        std::vector<Stress> sum(mesh_.nodes.size(), Stress{});
        std::vector<int> count(mesh_.nodes.size(), 0);
        for (std::size_t e = 0; e < elements_.size(); ++e) {
            std::array<Stress, 10> at{};
            const std::array<Stress, 4> inside = take(elements_[e]);
            for (std::size_t i = 0; i < 6; ++i) {
                const double middle = 0.25 * (inside[0][i] + inside[1][i] + inside[2][i] + inside[3][i]);
                for (std::size_t c = 0; c < 4; ++c) {
                    at[c][i] = middle + (inside[c][i] - middle) / (kNear - kFar);
                }
                for (std::size_t m = 0; m < 6; ++m) {
                    at[4 + m][i] = 0.5 * (at[kEnds[m][0]][i] + at[kEnds[m][1]][i]);
                }
            }
            for (std::size_t n = 0; n < 10; ++n) {
                const auto node = Index(mesh_.elements[e][n]);
                ++count[node];
                for (std::size_t i = 0; i < 6; ++i) {
                    sum[node][i] += at[n][i];
                }
            }
        }
        for (std::size_t n = 0; n < sum.size(); ++n) {
            for (auto& s : sum[n]) {
                s /= std::max(count[n], 1);
            }
        }
        return sum;
    }

    [[nodiscard]] std::vector<Stress> StressNow() const {
        return AtNodes([](const Element& e) {
            return std::array{e.points[0].stress, e.points[1].stress, e.points[2].stress, e.points[3].stress};
        });
    }

    [[nodiscard]] std::vector<double> StretchNow() const {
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

    void Keep() { frames_.push_back({time_, moved_, StressNow(), StretchNow()}); }

    /// Takes the flight and the turning of the whole part away, so that its bending is left.
    void LeaveFlightOut(std::vector<Vec3>& moved) const {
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

    ImpactOutput Results() {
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

    static constexpr double kOverlap = 0.2; // mm. Parts that already touch may overlap by this much

    const ImpactInput& in_;
    const Study& study_;
    VolumeMesh& mesh_;
    std::vector<Law> laws_;    // Of the parts
    std::vector<bool> moves_;  // The same
    std::vector<bool> meets_;  // For each two parts
    Vec3 way_;                 // Of the parts that move
    double speed_ = 0.0;       // mm/s
    bool floor_ = false;
    double friction_ = 0.0;    // On the floor
    bool stopped_ = false;     // By supports, and by nothing else
    double level_ = 0.0;       // Where the floor is, along way_
    std::vector<int> surface_; // Nodes
    std::vector<Triangle> triangles_;
    std::vector<Element> elements_;
    std::vector<std::size_t> firstOf_; // Of each node, in around_
    std::vector<std::pair<std::uint32_t, std::uint32_t>> around_; // The element, and the place of the node in it
    std::vector<double> mass_;    // t, with that of the nodes that follow
    std::vector<double> ownMass_;
    std::map<int, std::size_t> tieCount_;
    std::vector<Vec3> moved_;
    std::vector<Vec3> speeds_;
    std::vector<Vec3> force_;
    std::vector<double> overlap_;
    std::vector<Vec3> listed_; // moved_ when near_ was made
    std::vector<Near> near_;
    std::vector<Touch> touches_;
    double margin_ = 0.0;
    double movingMass_ = 0.0;
    double before_ = 0.0;
    double step_ = 0.0; // s
    double time_ = 0.0;
    std::size_t count_ = 0;
    bool unstable_ = false;
    Vec3 touch_; // N, on the moving parts
    std::vector<Frame> frames_;
    ImpactOutput out_;
};

} // namespace

kernel::Result<ImpactOutput> FollowImpact(const ImpactInput& input, VolumeMesh& mesh) {
    return Impact(input, mesh).Run();
}

} // namespace spark3d::simulation
