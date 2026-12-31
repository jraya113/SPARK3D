// The shapes of bends, reducers, branches and tees
#include "detail_parts.hpp"
#include "run_joints.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr std::size_t kPoints = 12; // Around a section: the corners of a rectangle and two on each side, or every 30 degrees
constexpr double kAsLarge = 1.02333;  // Twelve corners with the area of the circle, as RodShape makes them
constexpr double kNeck = 0.05;      // Meters. How far a branch stands out of its main duct

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Add(const Vec3& a, const Vec3& way, double by) {
    return {a.x + way.x * by, a.y + way.y * by, a.z + way.z * by};
}
Vec3 Unit(const Vec3& a) {
    const double length = std::sqrt(Dot(a, a));
    return length > 0.0 ? Vec3{a.x / length, a.y / length, a.z / length} : a;
}

/// One end of a run as its fitting sees it
struct Mouth {
    std::size_t run = 0;
    std::size_t end = 0;
    Vec3 out{}; // Away from the joint, into the run
    Vec3 side{};
    Vec3 up{};
    double width = 0.0;
    double height = 0.0;
    double length = 0.0;
    bool isRound = false;

    /// How thick it is in a direction
    [[nodiscard]] double Across(const Vec3& way) const { return isRound ? width : std::abs(Dot(way, side)) * width + std::abs(Dot(way, up)) * height; }
    /// A point around its section, from its middle
    [[nodiscard]] Vec3 Around(std::size_t i) const {
        double u = 0.0;
        double v = 0.0;
        if (isRound) {
            const double angle = std::numbers::pi * (1.25 + static_cast<double>(i) / 6.0);
            u = 0.5 * width * kAsLarge * std::cos(angle);
            v = 0.5 * width * kAsLarge * std::sin(angle);
        } else {
            const double part = static_cast<double>(i % 3) / 3.0 - 0.5;
            const std::array<std::array<double, 2>, 4> sides{{{part, -0.5}, {0.5, part}, {-part, 0.5}, {-0.5, -part}}};
            u = sides[i / 3][0] * width;
            v = sides[i / 3][1] * height;
        }
        return Add(Add({}, side, u), up, v);
    }
};

Mouth MouthOf(const std::vector<IfcElement>& parts, const RunJoint::End& end) {
    const auto& form = *parts[end.run].form;
    const auto axes = AxesOf(form);
    const double way = end.end == 0 ? 1.0 : -1.0;
    return {end.run, end.end, {axes.along.x * way, axes.along.y * way, axes.along.z * way}, axes.side, axes.up, form.width, form.height, axes.length, IsRound(parts[end.run].type, form)};
}

class Fitting {
public:
    [[nodiscard]] bool IsEmpty() const { return mesh_.triangles.empty(); }

    /// From one end around the corner to the other
    void AddBend(const Vec3& at, const Mouth& from, const Mouth& to, double trim) {
        const Vec3 way{-from.out.x, -from.out.y, -from.out.z};
        const double turn = std::acos(std::clamp(Dot(way, to.out), -1.0, 1.0));
        const Vec3 inward = Unit(Add(to.out, way, -Dot(to.out, way)));
        const Vec3 axis = Cross(way, inward);
        const Vec3 start = Add(at, from.out, trim);
        const bool isStraight = turn < 0.01;
        const double radius = isStraight ? 0.0 : trim / std::tan(turn * 0.5);
        const int steps = isStraight ? 1 : std::max(1, static_cast<int>(std::ceil(turn / (std::numbers::pi / 8.0) - 1e-6)));
        const auto turned = [&](const Vec3& p, double angle) {
            if (isStraight) {
                return p;
            }
            const Vec3 side = Cross(axis, p);
            const double c = std::cos(angle);
            const double s = std::sin(angle);
            const double k = Dot(axis, p) * (1.0 - c);
            return Vec3{p.x * c + side.x * s + axis.x * k, p.y * c + side.y * s + axis.y * k, p.z * c + side.z * s + axis.z * k};
        };
        const auto [first, step] = Matching(from, to, [&](const Vec3& p) { return turned(p, turn); });
        std::vector<std::array<Vec3, kPoints>> rings;
        for (int i = 0; i <= steps; ++i) {
            const double share = static_cast<double>(i) / steps;
            const double angle = turn * share;
            Vec3 middle = isStraight ? Add(start, way, 2.0 * trim * share) : Add(Add(start, way, radius * std::sin(angle)), inward, radius * (1.0 - std::cos(angle)));
            auto& ring = rings.emplace_back();
            for (std::size_t k = 0; k < kPoints; ++k) {
                const Vec3 a = turned(from.Around(k), angle);
                const Vec3 b = turned(to.Around((first + step * k) % kPoints), angle - turn);
                ring[k] = Add(Add(middle, a, 1.0 - share), b, share);
            }
        }
        AddRings(rings);
    }

    /// Straight out of the middle of another duct
    void AddNeck(const Vec3& at, const Mouth& branch, double from, double to) {
        std::vector<std::array<Vec3, kPoints>> rings(2);
        for (std::size_t k = 0; k < kPoints; ++k) {
            rings[0][k] = Add(Add(at, branch.out, from), branch.Around(k), 1.0);
            rings[1][k] = Add(Add(at, branch.out, to), branch.Around(k), 1.0);
        }
        AddRings(rings);
    }

    [[nodiscard]] ElementMesh Take() { return std::move(mesh_); }
    [[nodiscard]] double Skin() const { return skin_; } // Area in m2, without the open ends

private:
    /// Which point of `to` belongs to the first one of `from`, and whether they run the other way around
    template <typename Turned>
    static std::pair<std::size_t, std::size_t> Matching(const Mouth& from, const Mouth& to, const Turned& turned) {
        std::pair<std::size_t, std::size_t> best{0, 1};
        double least = std::numeric_limits<double>::infinity();
        for (std::size_t first = 0; first < kPoints; first += 3) {
            for (const std::size_t step : {std::size_t{1}, kPoints - 1}) {
                double sum = 0.0;
                for (std::size_t k = 0; k < kPoints; ++k) {
                    const Vec3 way = Add(turned(from.Around(k)), to.Around((first + step * k) % kPoints), -1.0);
                    sum += Dot(way, way);
                }
                if (sum < least - 1e-12) {
                    least = sum;
                    best = {first, step};
                }
            }
        }
        return best;
    }

    void AddRings(const std::vector<std::array<Vec3, kPoints>>& rings) {
        const auto first = static_cast<std::uint32_t>(mesh_.points.size());
        const std::size_t before = mesh_.triangles.size();
        for (const auto& ring : rings) {
            mesh_.points.insert(mesh_.points.end(), ring.begin(), ring.end());
        }
        constexpr auto n = static_cast<std::uint32_t>(kPoints);
        const auto last = first + static_cast<std::uint32_t>(rings.size() - 1) * n;
        for (std::uint32_t at = first; at < last; at += n) {
            for (std::uint32_t k = 0; k < n; ++k) {
                const std::uint32_t next = (k + 1) % n;
                mesh_.triangles.push_back({at + k, at + next, at + n + next});
                mesh_.triangles.push_back({at + k, at + n + next, at + n + k});
            }
        }
        for (std::size_t i = before; i < mesh_.triangles.size(); ++i) {
            const auto& t = mesh_.triangles[i];
            const Vec3 normal = Cross(Add(mesh_.points[t[1]], mesh_.points[t[0]], -1.0), Add(mesh_.points[t[2]], mesh_.points[t[0]], -1.0));
            skin_ += 0.5 * std::sqrt(Dot(normal, normal));
        }
        for (std::uint32_t k = 1; k + 1 < n; ++k) {
            mesh_.triangles.push_back({first, first + k + 1, first + k});
            mesh_.triangles.push_back({last, last + k, last + k + 1});
        }
        double volume = 0.0;
        for (std::size_t i = before; i < mesh_.triangles.size(); ++i) {
            const auto& t = mesh_.triangles[i];
            const Vec3& o = mesh_.points[first];
            volume += Dot(Add(mesh_.points[t[0]], o, -1.0), Cross(Add(mesh_.points[t[1]], o, -1.0), Add(mesh_.points[t[2]], o, -1.0)));
        }
        for (std::size_t i = before; volume < 0.0 && i < mesh_.triangles.size(); ++i) {
            std::swap(mesh_.triangles[i][1], mesh_.triangles[i][2]);
        }
    }

    ElementMesh mesh_;
    double skin_ = 0.0;
};

/// Works out one joint after the other.
class FittingMaker {
public:
    FittingMaker(const std::vector<IfcElement>& parts, bool withParts) : parts_(parts), withParts_(withParts) {}

    RunFittings Run() {
        for (const auto& joint : RunJointsOf(parts_)) {
            std::vector<Mouth> mouths;
            for (const auto& end : joint.ends) {
                mouths.push_back(MouthOf(parts_, end));
            }
            if (joint.through) {
                const Mouth main = MouthOf(parts_, {*joint.through, 0});
                AddNecks(joint.at, main, mouths, parts_[*joint.through], "Branch");
            } else if (mouths.size() == 2) {
                AddCorner(joint.at, mouths[0], mouths[1]);
            } else if (mouths.size() > 2) {
                AddTee(joint.at, std::move(mouths));
            }
        }
        return std::move(out_);
    }

private:
    void Trim(const Mouth& mouth, double by) { out_.trims[mouth.run][mouth.end] = by; }

    void AddCorner(const Vec3& at, const Mouth& a, const Mouth& b) {
        const double turn = std::acos(std::clamp(-Dot(a.out, b.out), -1.0, 1.0));
        const bool isSame = std::abs(a.width - b.width) < 1e-6 && std::abs(a.height - b.height) < 1e-6 && a.isRound == b.isRound;
        if (turn > 3.0 || (turn < 0.01 && isSame)) { // Back on itself, or one straight run in two pieces
            return;
        }
        const double room = 0.45 * std::min(a.length, b.length);
        double trim = std::max({std::abs(a.width - b.width), std::abs(a.height - b.height), 0.5 * std::min(a.width, b.width)}); // A reducer
        if (turn >= 0.01) {
            const Vec3 inward = Unit(Add(b.out, a.out, -Dot(b.out, a.out)));
            const Vec3 back = Unit(Add(a.out, b.out, -Dot(b.out, a.out)));
            trim = std::max(a.Across(inward), b.Across(back)) * std::tan(turn * 0.5);
        }
        trim = std::min(trim, room);
        Trim(a, trim);
        Trim(b, trim);
        Fitting fitting;
        if (withParts_) {
            fitting.AddBend(at, a, b, trim);
        }
        Keep(fitting, parts_[a.run], a, turn < 0.01 ? "Reducer" : "Bend " + std::to_string(std::lround(turn * 180.0 / std::numbers::pi)) + "°");
    }

    /// The two that go on straight, and the others as branches out of them
    void AddTee(const Vec3& at, std::vector<Mouth> mouths) {
        std::size_t first = 0;
        std::size_t second = 1;
        for (std::size_t i = 0; i < mouths.size(); ++i) {
            for (std::size_t j = i + 1; j < mouths.size(); ++j) {
                if (Dot(mouths[i].out, mouths[j].out) < Dot(mouths[first].out, mouths[second].out) - 1e-9) {
                    first = i;
                    second = j;
                }
            }
        }
        const Mouth a = mouths[first];
        const Mouth b = mouths[second];
        mouths.erase(mouths.begin() + static_cast<std::ptrdiff_t>(second));
        mouths.erase(mouths.begin() + static_cast<std::ptrdiff_t>(first));
        double widest = 0.0;
        for (const auto& branch : mouths) {
            widest = std::max(widest, branch.Across(a.out));
        }
        const double turn = std::acos(std::clamp(-Dot(a.out, b.out), -1.0, 1.0));
        const double trim = std::min(std::max(widest * 0.5 + kNeck, turn > 0.01 ? a.width * std::tan(std::min(turn, 2.0) * 0.5) : 0.0), 0.45 * std::min(a.length, b.length));
        Fitting fitting;
        Trim(a, trim);
        Trim(b, trim);
        if (withParts_) {
            fitting.AddBend(at, a, b, trim);
        }
        const std::string name = mouths.size() == 1 ? "Tee" : "Cross";
        AddNecks(at, a, mouths, parts_[a.run], name, std::move(fitting));
    }

    void AddNecks(const Vec3& at, const Mouth& main, const std::vector<Mouth>& branches, const IfcElement& host, const std::string& name, Fitting fitting = {}) {
        for (const auto& branch : branches) {
            const double half = main.Across(branch.out) * 0.5;
            const double to = std::min(half + kNeck, 0.45 * branch.length);
            Trim(branch, to);
            if (withParts_) {
                fitting.AddNeck(at, branch, std::min(half, to) * 0.5, to);
            }
        }
        if (!branches.empty()) {
            Keep(fitting, host, main, name);
        }
    }

    void Keep(Fitting& fitting, const IfcElement& host, const Mouth& mouth, const std::string& name) {
        if (!withParts_ || fitting.IsEmpty()) {
            return;
        }
        auto part = DetailOf(host, host.type, "Fitting", name, host.materialName);
        part.discipline = IfcDiscipline::MEP;
        part.ifcClass = host.type == IfcElementType::Duct ? "IFCDUCTFITTING" : "IFCPIPEFITTING";
        part.systems = host.systems;
        part.color = host.color;
        const double wall = host.type == IfcElementType::Duct ? DuctSheetThickness(std::max(mouth.width, mouth.height)) : PipeWallThickness(mouth.width, host.materialName);
        part.properties[kSolidVolume] = NumberText(fitting.Skin() * wall);
        SetShape(part, fitting.Take());
        out_.parts[host.globalId].push_back(std::move(part));
    }

    const std::vector<IfcElement>& parts_;
    bool withParts_;
    RunFittings out_;
};

} // namespace

RunFittings FittingsOf(const std::vector<IfcElement>& parts, bool withParts) {
    return FittingMaker(parts, withParts).Run();
}

} // namespace spark3d::bim
