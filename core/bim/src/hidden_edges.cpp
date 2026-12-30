#include "hidden_edges.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kNear = 1e-3;     // A face hides only what is more than a millimeter behind it.
constexpr double kInside = 1e-5;   // A line on the edge of a face counts as behind it.
constexpr double kFlat = 0.94;     // Cosine of the angle from which on two faces have an edge between them

using Stretch = std::pair<double, double>;

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 NormalOf(const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 u = Minus(b, a);
    const Vec3 v = Minus(c, a);
    const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const double size = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return size > 1e-14 ? Vec3{n.x / size, n.y / size, n.z / size} : Vec3{};
}

/// What is left of 0 to 1 without the stretches
std::vector<Stretch> Rest(std::vector<Stretch> taken) {
    std::sort(taken.begin(), taken.end());
    std::vector<Stretch> out;
    double at = 0.0;
    for (const auto& [from, to] : taken) {
        if (from > at) {
            out.emplace_back(at, from);
        }
        at = std::max(at, to);
    }
    if (at < 1.0) {
        out.emplace_back(at, 1.0);
    }
    return out;
}

Point2 Between(const Point2& a, const Point2& b, double t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

/// A face that is turned to the viewer
struct Face {
    std::array<Vec3, 3> at;
    Vec3 normal;

    [[nodiscard]] double Front() const { return std::max({at[0].z, at[1].z, at[2].z}); }
    [[nodiscard]] double HeightOver(const Point2& p) const { return at[0].z - (normal.x * (p.x - at[0].x) + normal.y * (p.y - at[0].y)) / normal.z; }
};

struct Rect {
    double minX = 1e300;
    double minY = 1e300;
    double maxX = -1e300;
    double maxY = -1e300;
    void Add(double x, double y) {
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
    }
    [[nodiscard]] bool Meets(const Rect& b) const { return minX <= b.maxX && b.minX <= maxX && minY <= b.maxY && b.minY <= maxY; }
};

/// The faces that can hide something, sorted by where they are
class Faces {
public:
    void Add(const Face& face) { faces_.push_back(face); }

    void Sort() {
        // The nearest ones come first, because they hide the most.
        std::sort(faces_.begin(), faces_.end(), [](const Face& a, const Face& b) { return a.Front() > b.Front(); });
        Rect all;
        for (const auto& face : faces_) {
            for (const auto& p : face.at) {
                all.Add(p.x, p.y);
            }
        }
        origin_ = all;
        const double side = std::sqrt(std::max(1e-6, (all.maxX - all.minX) * (all.maxY - all.minY)) / std::max<std::size_t>(1, faces_.size()));
        cell_ = faces_.empty() ? 1.0 : std::max({side * 2.0, (all.maxX - all.minX) / kMostCells, (all.maxY - all.minY) / kMostCells, 0.05});
        seen_.assign(faces_.size(), 0);
        for (std::size_t i = 0; i < faces_.size(); ++i) {
            Rect box;
            for (const auto& p : faces_[i].at) {
                box.Add(p.x, p.y);
            }
            ForCells(box, [&](std::int64_t key) { cells_[key].push_back(static_cast<std::uint32_t>(i)); });
        }
    }

    /// Calls `use` once for each face that may lie over the rectangle and reaches above `height`, until it returns false.
    template <typename Use>
    void Over(const Rect& box, double height, const Use& use) {
        ++round_;
        bool goesOn = true;
        ForCells(box, [&](std::int64_t key) {
            const auto cell = goesOn ? cells_.find(key) : cells_.end();
            if (cell == cells_.end()) {
                return;
            }
            for (const auto i : cell->second) {
                if (faces_[i].Front() <= height) {
                    break;
                }
                if (seen_[i] != round_) {
                    seen_[i] = round_;
                    if (!use(faces_[i])) {
                        goesOn = false;
                        return;
                    }
                }
            }
        });
    }

private:
    static constexpr double kMostCells = 1000.0;

    template <typename Use>
    void ForCells(const Rect& box, const Use& use) const {
        const auto number = [&](double value, double from) { return static_cast<std::int64_t>(std::floor((value - from) / cell_)); };
        for (auto x = number(box.minX, origin_.minX); x <= number(box.maxX, origin_.minX); ++x) {
            for (auto y = number(box.minY, origin_.minY); y <= number(box.maxY, origin_.minY); ++y) {
                use(x * 1000003 + y);
            }
        }
    }

    std::vector<Face> faces_;
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells_;
    std::vector<std::uint32_t> seen_;
    std::uint32_t round_ = 0;
    Rect origin_;
    double cell_ = 1.0;
};

/// Keeps the part of `at` where the value, which goes evenly from `a` to `b`, is above 0.
void Limit(Stretch& at, double a, double b) {
    if (a <= 0.0 && b <= 0.0) {
        at.second = at.first;
    } else if (a <= 0.0) {
        at.first = std::max(at.first, a / (a - b));
    } else if (b <= 0.0) {
        at.second = std::min(at.second, a / (a - b));
    }
}

/// Where the face hides the line
Stretch HiddenBy(const Face& face, const Vec3& from, const Vec3& to, std::optional<double> plane) {
    Stretch out{0.0, 1.0};
    for (std::size_t i = 0; i < 3 && out.first < out.second; ++i) {
        const Vec3& a = face.at[i];
        const Vec3& b = face.at[(i + 1) % 3];
        const double size = std::hypot(b.x - a.x, b.y - a.y);
        const auto beside = [&](const Vec3& p) { return ((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / size + kInside; };
        Limit(out, beside(from), beside(to));
    }
    const double first = face.HeightOver({from.x, from.y});
    const double last = face.HeightOver({to.x, to.y});
    Limit(out, first - from.z - kNear, last - to.z - kNear);
    if (plane) {
        Limit(out, *plane - first + kInside, *plane - last + kInside);
    }
    return out;
}

struct Edge3 {
    Vec3 from{};
    Vec3 to{};
};

/// The edges between faces that are not flat, as far as a face beside them is turned to the viewer
class EdgeFinder {
public:
    explicit EdgeFinder(const ElementMesh& mesh) {
        for (const auto& t : mesh.triangles) {
            const Vec3 normal = NormalOf(mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]);
            if (normal == Vec3{}) {
                continue;
            }
            for (std::size_t i = 0; i < 3; ++i) {
                const Vec3& a = mesh.points[t[i]];
                const Vec3& b = mesh.points[t[(i + 1) % 3]];
                const Key from = KeyOf(a);
                const Key to = KeyOf(b);
                auto& beside = edges_[std::minmax(from, to)];
                beside.edge = {a, b};
                beside.normals.push_back(normal);
            }
        }
    }

    template <typename Use>
    void ForEach(const Use& use) const {
        constexpr double kSeen = 1e-6;
        for (const auto& [key, beside] : edges_) {
            const auto& n = beside.normals;
            const bool isSeen = std::any_of(n.begin(), n.end(), [](const Vec3& each) { return each.z > kSeen; });
            if (!isSeen) {
                continue;
            }
            const bool isFold = n.size() != 2 || n[0].x * n[1].x + n[0].y * n[1].y + n[0].z * n[1].z < kFlat || (n[0].z > kSeen) != (n[1].z > kSeen);
            if (isFold) {
                use(beside.edge);
            }
        }
    }

private:
    using Key = std::tuple<long long, long long, long long>;
    struct Beside {
        Edge3 edge;
        std::vector<Vec3> normals;
    };
    static Key KeyOf(const Vec3& p) {
        constexpr double kSteps = 1e4; // A tenth of a millimeter
        return {std::llround(p.x * kSteps), std::llround(p.y * kSteps), std::llround(p.z * kSteps)};
    }
    std::map<std::pair<Key, Key>, Beside> edges_;
};

Rect Around(const std::vector<Loop>& loops) {
    Rect out;
    for (const auto& loop : loops) {
        for (const auto& p : loop) {
            out.Add(p.x, p.y);
        }
    }
    return out;
}

/// The stretches of a line that lie on another one, or nothing
std::optional<Stretch> Shared(const SeenEdge& a, const SeenEdge& b) {
    const double wayX = a.to.x - a.from.x;
    const double wayY = a.to.y - a.from.y;
    const double length = std::hypot(wayX, wayY);
    const auto beside = [&](const Point2& p) { return std::abs((p.x - a.from.x) * wayY - (p.y - a.from.y) * wayX) / length; };
    constexpr double kSame = 5e-4;
    if (length < kSame || beside(b.from) > kSame || beside(b.to) > kSame) {
        return std::nullopt;
    }
    const auto along = [&](const Point2& p) { return ((p.x - a.from.x) * wayX + (p.y - a.from.y) * wayY) / (length * length); };
    const double first = along(b.from);
    const double last = along(b.to);
    const Stretch out{std::max(0.0, std::min(first, last)), std::min(1.0, std::max(first, last))};
    return (out.second - out.first) * length > kSame ? std::optional(out) : std::nullopt;
}

} // namespace

std::vector<Stretch> InsideOf(const std::vector<Loop>& loops, const Point2& from, const Point2& to) {
    std::vector<double> stops{0.0, 1.0};
    const double wayX = to.x - from.x;
    const double wayY = to.y - from.y;
    const auto side = [&](const Point2& p) { return (p.y - from.y) * wayX - (p.x - from.x) * wayY; };
    for (const auto& loop : loops) {
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Point2& a = loop[i];
            const Point2& b = loop[(i + 1) % loop.size()];
            const double first = side(a);
            const double last = side(b);
            if ((first > 0.0) == (last > 0.0)) {
                continue;
            }
            const Point2 at = Between(a, b, first / (first - last));
            const double t = ((at.x - from.x) * wayX + (at.y - from.y) * wayY) / (wayX * wayX + wayY * wayY);
            if (t > 0.0 && t < 1.0) {
                stops.push_back(t);
            }
        }
    }
    std::sort(stops.begin(), stops.end());
    const auto isInside = [&](const Point2& p) {
        bool inside = false;
        for (const auto& loop : loops) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2& a = loop[i];
                const Point2& b = loop[(i + 1) % loop.size()];
                if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
                    inside = !inside;
                }
            }
        }
        return inside;
    };
    std::vector<Stretch> out;
    for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
        if (stops[i + 1] - stops[i] > 1e-9 && isInside(Between(from, to, (stops[i] + stops[i + 1]) * 0.5))) {
            if (!out.empty() && out.back().second == stops[i]) {
                out.back().second = stops[i + 1];
            } else {
                out.emplace_back(stops[i], stops[i + 1]);
            }
        }
    }
    return out;
}

std::vector<SeenEdge> SeenEdgesOf(const std::vector<TurnedShape>& shapes, std::optional<double> plane) {
    Faces faces;
    std::vector<Rect> cuts;
    for (const auto& shape : shapes) {
        cuts.push_back(Around(shape.cut));
        for (const auto& t : shape.mesh.triangles) {
            Face face{{shape.mesh.points[t[0]], shape.mesh.points[t[1]], shape.mesh.points[t[2]]}, {}};
            face.normal = NormalOf(face.at[0], face.at[1], face.at[2]);
            if (face.normal.z > 1e-6 && (!plane || std::min({face.at[0].z, face.at[1].z, face.at[2].z}) < *plane)) {
                faces.Add(face);
            }
        }
    }
    faces.Sort();
    std::vector<SeenEdge> out;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        EdgeFinder(shapes[i].mesh).ForEach([&](Edge3 edge) {
            if (plane) { // Only what is below the plane
                Stretch below{0.0, 1.0};
                Limit(below, *plane - edge.from.z - kInside, *plane - edge.to.z - kInside);
                if (below.first >= below.second) {
                    return;
                }
                const auto at = [&](double t) {
                    return Vec3{edge.from.x + (edge.to.x - edge.from.x) * t, edge.from.y + (edge.to.y - edge.from.y) * t, edge.from.z + (edge.to.z - edge.from.z) * t};
                };
                edge = {at(below.first), at(below.second)};
            }
            const Point2 from{edge.from.x, edge.from.y};
            const Point2 to{edge.to.x, edge.to.y};
            const double length = std::hypot(to.x - from.x, to.y - from.y);
            if (length < kNear) {
                return; // It points at the viewer.
            }
            Rect box;
            box.Add(from.x, from.y);
            box.Add(to.x, to.y);
            std::vector<Stretch> hidden;
            faces.Over(box, std::min(edge.from.z, edge.to.z), [&](const Face& face) {
                if (const auto by = HiddenBy(face, edge.from, edge.to, plane); by.first < by.second) {
                    hidden.push_back(by);
                    return !Rest(hidden).empty();
                }
                return true;
            });
            for (std::size_t k = 0; k < shapes.size(); ++k) {
                if (!shapes[k].cut.empty() && cuts[k].Meets(box)) {
                    const auto under = InsideOf(shapes[k].cut, from, to);
                    hidden.insert(hidden.end(), under.begin(), under.end());
                }
            }
            for (const auto& [first, last] : Rest(std::move(hidden))) {
                if ((last - first) * length > kNear) {
                    out.push_back({i, Between(from, to, first), Between(from, to, last)});
                }
            }
        });
    }
    return out;
}

std::vector<SeenEdge> CutEdgesOf(const std::vector<TurnedShape>& shapes, const std::vector<std::string>& materials) {
    std::map<std::string, std::vector<SeenEdge>> all;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        for (const auto& loop : shapes[i].cut) {
            for (std::size_t k = 0; k < loop.size(); ++k) {
                all[materials[i]].push_back({i, loop[k], loop[(k + 1) % loop.size()]});
            }
        }
    }
    std::vector<SeenEdge> out;
    for (const auto& [material, edges] : all) {
        for (const auto& edge : edges) {
            Rect box;
            box.Add(edge.from.x, edge.from.y);
            box.Add(edge.to.x, edge.to.y);
            std::vector<Stretch> shared;
            for (const auto& other : edges) {
                Rect near;
                near.Add(other.from.x, other.from.y);
                near.Add(other.to.x, other.to.y);
                if (other.shape != edge.shape && near.Meets(box)) {
                    if (const auto both = Shared(edge, other)) {
                        shared.push_back(*both);
                    }
                }
            }
            const double length = std::hypot(edge.to.x - edge.from.x, edge.to.y - edge.from.y);
            for (const auto& [first, last] : Rest(std::move(shared))) {
                if ((last - first) * length > kNear) {
                    out.push_back({edge.shape, Between(edge.from, edge.to, first), Between(edge.from, edge.to, last)});
                }
            }
        }
    }
    return out;
}

} // namespace spark3d::bim
