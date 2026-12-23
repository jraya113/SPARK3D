#include "spark3d/inspection/surface_checks.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace spark3d::inspection {

namespace {

using kernel::Vec3;

constexpr double kFar = std::numeric_limits<double>::max();

Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
Vec3 Minus(const Vec3& a, const Vec3& b) {
    return Add(a, b, -1.0);
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Norm(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}
double Part(const Vec3& v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}
Vec3 At(const std::vector<std::array<float, 3>>& points, std::uint32_t i) {
    return {points[i][0], points[i][1], points[i][2]};
}

struct Box {
    Vec3 low{kFar, kFar, kFar};
    Vec3 high{-kFar, -kFar, -kFar};

    void Take(const Vec3& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
};

/// Finds what a ray hits, without looking at every triangle.
class Tree {
public:
    explicit Tree(const Surface& mesh) {
        for (const auto& t : mesh.triangles) {
            const Vec3 a = At(mesh.points, t[0]);
            corners_.push_back({a, Minus(At(mesh.points, t[1]), a), Minus(At(mesh.points, t[2]), a)});
        }
        order_.resize(corners_.size());
        std::iota(order_.begin(), order_.end(), std::size_t{0});
        Build(0, order_.size());
    }

    /// The distance to the first triangle on the ray, or kFar. `direction` has length 1.
    [[nodiscard]] double Hit(const Vec3& from, const Vec3& direction) const {
        double nearest = kFar;
        std::vector<std::size_t> open{0};
        while (!open.empty()) {
            const Node& node = nodes_[open.back()];
            open.pop_back();
            if (!Meets(node.box, from, direction, nearest)) {
                continue;
            }
            if (node.right != 0) {
                open.push_back(node.right);
                open.push_back(node.left);
                continue;
            }
            for (std::size_t i = node.first; i < node.last; ++i) {
                nearest = std::min(nearest, HitOne(corners_[order_[i]], from, direction));
            }
        }
        return nearest;
    }

private:
    struct Corner {
        Vec3 a, ab, ac;
    };
    struct Node {
        Box box;
        std::size_t left = 0;
        std::size_t right = 0; // 0 for a node without children
        std::size_t first = 0;
        std::size_t last = 0;
    };

    static Vec3 Middle(const Corner& c) { return Add(Add(c.a, c.ab, 1.0 / 3.0), c.ac, 1.0 / 3.0); }

    std::size_t Build(std::size_t first, std::size_t last) {
        const std::size_t index = nodes_.size();
        nodes_.emplace_back();
        Box box;
        Box middles;
        for (std::size_t i = first; i < last; ++i) {
            const Corner& c = corners_[order_[i]];
            box.Take(c.a);
            box.Take(Add(c.a, c.ab));
            box.Take(Add(c.a, c.ac));
            middles.Take(Middle(c));
        }
        nodes_[index].box = box;
        nodes_[index].first = first;
        nodes_[index].last = last;
        if (last - first <= 4) {
            return index;
        }
        const Vec3 size = Minus(middles.high, middles.low);
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const std::size_t half = first + (last - first) / 2;
        const auto at = [this](std::size_t i) { return order_.begin() + static_cast<std::ptrdiff_t>(i); };
        std::nth_element(at(first), at(half), at(last), [&](std::size_t a, std::size_t b) {
            return Part(Middle(corners_[a]), axis) < Part(Middle(corners_[b]), axis);
        });
        const std::size_t left = Build(first, half);
        const std::size_t right = Build(half, last);
        nodes_[index].left = left;
        nodes_[index].right = right;
        return index;
    }

    static bool Meets(const Box& box, const Vec3& from, const Vec3& direction, double nearest) {
        double enter = 0.0;
        double leave = nearest;
        for (int axis = 0; axis < 3; ++axis) {
            const double d = Part(direction, axis);
            const double low = Part(box.low, axis) - Part(from, axis);
            const double high = Part(box.high, axis) - Part(from, axis);
            if (std::abs(d) < 1.0e-12) {
                if (low > 0.0 || high < 0.0) {
                    return false;
                }
                continue;
            }
            enter = std::max(enter, std::min(low / d, high / d));
            leave = std::min(leave, std::max(low / d, high / d));
        }
        return enter <= leave * (1.0 + 1.0e-12) + 1.0e-12;
    }

    static double HitOne(const Corner& c, const Vec3& from, const Vec3& direction) {
        const Vec3 p = Cross(direction, c.ac);
        const double det = Dot(c.ab, p);
        if (std::abs(det) < 1.0e-12 * Norm(c.ab) * Norm(c.ac)) {
            return kFar; // Along the triangle
        }
        const Vec3 s = Minus(from, c.a);
        const double u = Dot(s, p) / det;
        const Vec3 q = Cross(s, c.ab);
        const double v = Dot(direction, q) / det;
        const double t = Dot(c.ac, q) / det;
        constexpr double kEdge = 1.0e-9; // Rays through an edge hit one of its triangles at least.
        return u < -kEdge || v < -kEdge || u + v > 1.0 + kEdge || t < 0.0 ? kFar : t;
    }

    std::vector<Corner> corners_;
    std::vector<std::size_t> order_;
    std::vector<Node> nodes_;
};

double SizeOf(const Surface& mesh) {
    Box box;
    for (const auto& p : mesh.points) {
        box.Take({p[0], p[1], p[2]});
    }
    return mesh.points.empty() ? 0.0 : Norm(Minus(box.high, box.low));
}

/// The middle of a triangle, its normal and its area.
struct Spot {
    Vec3 middle{};
    Vec3 normal{};
    double area = 0.0;
};
Spot SpotOf(const Surface& surface, std::size_t index) {
    const auto& t = surface.triangles[index];
    const Vec3 a = At(surface.points, t[0]);
    const Vec3 b = At(surface.points, t[1]);
    const Vec3 c = At(surface.points, t[2]);
    const Vec3 n = Cross(Minus(b, a), Minus(c, a));
    const double length = Norm(n);
    Spot spot;
    spot.middle = {(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, (a.z + b.z + c.z) / 3.0};
    spot.area = 0.5 * length;
    if (length > 0.0) {
        spot.normal = {n.x / length, n.y / length, n.z / length};
    }
    return spot;
}

} // namespace

Surface Divide(const Surface& mesh, std::size_t most) {
    Surface surface{mesh.points, {}};
    const double longest = SizeOf(mesh) / 130.0;
    std::vector<std::array<std::uint32_t, 3>> open = mesh.triangles;
    while (!open.empty()) {
        const auto t = open.back();
        open.pop_back();
        std::array<double, 3> sides{};
        for (std::size_t i = 0; i < 3; ++i) {
            sides[i] = Norm(Minus(At(surface.points, t[(i + 1) % 3]), At(surface.points, t[i])));
        }
        const auto i = static_cast<std::size_t>(std::max_element(sides.begin(), sides.end()) - sides.begin());
        if (sides[i] <= longest || surface.triangles.size() + open.size() + 2 > most) {
            surface.triangles.push_back(t);
            continue;
        }
        const auto from = t[i];
        const auto to = t[(i + 1) % 3];
        const auto other = t[(i + 2) % 3];
        const auto middle = static_cast<std::uint32_t>(surface.points.size());
        std::array<float, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) {
            p[k] = 0.5F * (surface.points[from][k] + surface.points[to][k]);
        }
        surface.points.push_back(p);
        open.push_back({from, middle, other});
        open.push_back({middle, to, other});
    }
    return surface;
}

kernel::Result<DraftCheck> CheckDraft(const Surface& mesh, const Vec3& pull, double leastDegrees) {
    using Out = kernel::Result<DraftCheck>;
    const double length = Norm(pull);
    if (length < 1.0e-12) {
        return Out::Failure("The pull direction has no length");
    }
    if (mesh.triangles.empty()) {
        return Out::Failure("The body has no surface");
    }
    const Vec3 up{pull.x / length, pull.y / length, pull.z / length};
    const Vec3 down{-up.x, -up.y, -up.z};
    const Tree tree(mesh);
    const double aside = 1.0e-4 * SizeOf(mesh); // Off the surface, so that a ray doesn't hit where it starts
    const double least = std::sin(std::clamp(leastDegrees, 0.0, 89.0) * std::numbers::pi / 180.0);
    constexpr double kLevel = 1.0e-4; // Points have few digits, so a straight wall is never quite straight.
    DraftCheck check{Divide(mesh), {}, {}};
    check.release.reserve(check.surface.triangles.size());
    for (std::size_t i = 0; i < check.surface.triangles.size(); ++i) {
        const Spot spot = SpotOf(check.surface, i);
        const double slope = Dot(spot.normal, up);
        const Vec3 from = Add(spot.middle, spot.normal, aside);
        const bool offUp = slope > -kLevel && tree.Hit(from, up) == kFar;
        const bool offDown = !offUp && slope < kLevel && tree.Hit(from, down) == kFar;
        Release release = Release::Undercut;
        if (offUp || offDown) {
            release = std::abs(slope) < least - 1.0e-6 ? Release::Shallow : offUp ? Release::Cavity : Release::Core;
        }
        check.release.push_back(release);
        check.areas[static_cast<std::size_t>(release)] += spot.area;
    }
    return Out::Success(std::move(check));
}

double ThicknessCheck::ShareBelow(double limit) const {
    double all = 0.0;
    double part = 0.0;
    for (std::size_t i = 0; i < areas.size(); ++i) {
        all += areas[i];
        part += thickness[i] < limit ? areas[i] : 0.0;
    }
    return all > 0.0 ? part / all : 0.0;
}

double ThicknessCheck::ShareAbove(double limit) const {
    double all = 0.0;
    double part = 0.0;
    for (std::size_t i = 0; i < areas.size(); ++i) {
        all += areas[i];
        part += thickness[i] > limit ? areas[i] : 0.0;
    }
    return all > 0.0 ? part / all : 0.0;
}

kernel::Result<ThicknessCheck> CheckThickness(const Surface& mesh) {
    using Out = kernel::Result<ThicknessCheck>;
    if (mesh.triangles.empty()) {
        return Out::Failure("The body has no surface");
    }
    const Tree tree(mesh);
    const double aside = 1.0e-5 * SizeOf(mesh);
    ThicknessCheck check;
    check.surface = Divide(mesh);
    check.least = kFar;
    for (std::size_t i = 0; i < check.surface.triangles.size(); ++i) {
        const Spot spot = SpotOf(check.surface, i);
        const Vec3 inwards{-spot.normal.x, -spot.normal.y, -spot.normal.z};
        const double hit = spot.area > 0.0 ? tree.Hit(Add(spot.middle, inwards, aside), inwards) : kFar;
        const double thickness = hit == kFar ? 0.0 : hit + aside;
        check.thickness.push_back(thickness);
        // Without a wall behind it the surface is open there, and has no thickness to speak of.
        check.areas.push_back(hit == kFar ? 0.0 : spot.area);
        if (hit != kFar) {
            check.least = std::min(check.least, thickness);
            check.most = std::max(check.most, thickness);
        }
    }
    if (check.least == kFar) {
        return Out::Failure("Only a solid body has a wall thickness");
    }
    return Out::Success(std::move(check));
}

kernel::Result<OverhangCheck> CheckOverhang(const Surface& mesh, const Vec3& up, double mostDegrees) {
    using Out = kernel::Result<OverhangCheck>;
    const double length = Norm(up);
    if (length < 1.0e-12) {
        return Out::Failure("The print direction has no length");
    }
    if (mesh.triangles.empty()) {
        return Out::Failure("The body has no surface");
    }
    const Vec3 above{up.x / length, up.y / length, up.z / length};
    const Vec3 below{-above.x, -above.y, -above.z};
    double low = std::numeric_limits<double>::max();
    double high = -low;
    for (std::uint32_t i = 0; i < mesh.points.size(); ++i) {
        const double at = Dot(At(mesh.points, i), above);
        low = std::min(low, at);
        high = std::max(high, at);
    }
    const double limit = std::clamp(mostDegrees, 0.0, 90.0);
    // The sine of the angle by which a wall leans over is how much its normal points down.
    const double most = std::sin(limit * std::numbers::pi / 180.0) + 1.0e-4;
    const double close = std::sin(std::max(0.0, limit - 10.0) * std::numbers::pi / 180.0) + 1.0e-4;
    const double aside = 1.0e-4 * SizeOf(mesh);
    const Tree tree(mesh);
    OverhangCheck check;
    check.surface = Divide(mesh);
    check.height = high - low;
    check.printing.reserve(check.surface.triangles.size());
    for (std::size_t i = 0; i < check.surface.triangles.size(); ++i) {
        const Spot spot = SpotOf(check.surface, i);
        const double down = Dot(spot.normal, below);
        const double over = Dot(spot.middle, above) - low;
        Printing printing = Printing::Good;
        if (down > 0.999 && over < 0.05) {
            printing = Printing::Bed;
        } else if (down > most) {
            printing = Printing::Overhang;
            const double reach = tree.Hit(Add(spot.middle, spot.normal, aside), below); // The support may stand on the part.
            check.support += spot.area * down * std::min(over, reach == kFar ? over : reach);
        } else if (down > close) {
            printing = Printing::Steep;
        }
        check.printing.push_back(printing);
        check.areas[static_cast<std::size_t>(printing)] += spot.area;
    }
    return Out::Success(std::move(check));
}

std::vector<PrintPlace> RankPrintPlaces(const Surface& mesh, double mostDegrees, std::size_t most) {
    // The largest flat sides, each with the area that could lie on the bed
    std::vector<std::pair<Vec3, double>> sides;
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        const Spot spot = SpotOf(mesh, i);
        const auto same = std::find_if(sides.begin(), sides.end(), [&](const auto& side) { return Dot(side.first, spot.normal) > 0.9999; });
        if (same != sides.end()) {
            same->second += spot.area;
        } else if (spot.area > 0.0 && sides.size() < 2000) {
            sides.emplace_back(spot.normal, spot.area);
        }
    }
    std::sort(sides.begin(), sides.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (sides.size() > 14) {
        sides.resize(14);
    }
    std::vector<PrintPlace> out;
    for (const auto& [normal, area] : sides) {
        const Vec3 up{-normal.x, -normal.y, -normal.z};
        const auto check = CheckOverhang(mesh, up, mostDegrees);
        if (check && check.value.Area(Printing::Bed) > 1.0e-3 * area) {
            out.push_back({up, check.value.support, check.value.Area(Printing::Bed), check.value.height});
        }
    }
    double volume = 1.0; // Of the space that the part fills, for the scale of the comparison
    for (const auto& place : out) {
        volume = std::max(volume, place.bed * place.height);
    }
    std::stable_sort(out.begin(), out.end(), [volume](const PrintPlace& a, const PrintPlace& b) {
        const auto cost = [volume](const PrintPlace& p) { return p.support / volume + 0.02 * p.height / std::max(1.0, std::sqrt(p.bed)); };
        return cost(a) < cost(b);
    });
    if (out.size() > most) {
        out.resize(most);
    }
    return out;
}

} // namespace spark3d::inspection
