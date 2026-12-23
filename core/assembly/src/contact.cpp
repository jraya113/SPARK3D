#include "spark3d/assembly/contact.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::assembly {

namespace {

using kernel::Plane3;
using kernel::Vec3;

constexpr double kFar = std::numeric_limits<double>::max();

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }

struct Box {
    Vec3 min{kFar, kFar, kFar};
    Vec3 max{-kFar, -kFar, -kFar};

    void Add(const Vec3& p) {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    void Add(const Box& other) {
        Add(other.min);
        Add(other.max);
    }
};

using Triangle = std::array<Vec3, 3>;

Vec3 CenterOf(const Triangle& t) { return (t[0] + t[1] + t[2]) * (1.0 / 3.0); }

struct Node {
    Box box;
    int first = 0; // Of the triangles for a leaf, or the left child. The right one follows it
    int count = 0; // 0 for a node with children
};

/// A turn and a move.
struct Motion {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, move{};

    [[nodiscard]] Vec3 Turn(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
    [[nodiscard]] Vec3 operator()(const Vec3& p) const { return Turn(p) + move; }
    [[nodiscard]] Box operator()(const Box& box) const {
        const Vec3 center = (*this)((box.min + box.max) * 0.5);
        const Vec3 half = (box.max - box.min) * 0.5;
        const Vec3 reach{std::abs(x.x) * half.x + std::abs(y.x) * half.y + std::abs(z.x) * half.z,
                         std::abs(x.y) * half.x + std::abs(y.y) * half.y + std::abs(z.y) * half.z,
                         std::abs(x.z) * half.x + std::abs(y.z) * half.y + std::abs(z.z) * half.z};
        return {center - reach, center + reach};
    }
};

/// From the coordinates of a part at `from` to those of one at `to`.
Motion Between(const Plane3& from, const Plane3& to) {
    const Vec3 toY = Cross(to.normal, to.xDir);
    const auto seen = [&](const Vec3& v) { return Vec3{Dot(v, to.xDir), Dot(v, toY), Dot(v, to.normal)}; };
    return {seen(from.xDir), seen(Cross(from.normal, from.xDir)), seen(from.normal), seen(from.origin - to.origin)};
}

bool Apart(const Box& a, const Box& b, double tolerance) {
    return a.min.x > b.max.x - tolerance || b.min.x > a.max.x - tolerance || a.min.y > b.max.y - tolerance ||
           b.min.y > a.max.y - tolerance || a.min.z > b.max.z - tolerance || b.min.z > a.max.z - tolerance;
}

Vec3 NormalOf(const Triangle& t) {
    const Vec3 n = Cross(t[1] - t[0], t[2] - t[0]);
    const double length = Length(n);
    return length > 1.0e-12 ? n * (1.0 / length) : Vec3{};
}

std::pair<double, double> RangeAlong(const Triangle& t, const Vec3& axis) {
    const auto [low, high] = std::minmax({Dot(t[0], axis), Dot(t[1], axis), Dot(t[2], axis)});
    return {low, high};
}

/// The normal of the face that was hit, when no move of up to `tolerance` takes the triangles apart.
std::optional<Vec3> Crossing(const Triangle& a, const Triangle& b, double tolerance) {
    // How far one has to move along an axis until it has left the other one
    const auto depth = [&](const Vec3& axis) {
        const auto [lowA, highA] = RangeAlong(a, axis);
        const auto [lowB, highB] = RangeAlong(b, axis);
        return std::min(highA - lowB, highB - lowA);
    };
    const Vec3 normalB = NormalOf(b);
    const double depthA = depth(normalB);
    if (depthA <= tolerance) {
        return std::nullopt;
    }
    const Vec3 normalA = NormalOf(a);
    const double depthB = depth(normalA);
    if (depthB <= tolerance) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 edgeA = a[(i + 1) % 3] - a[i];
        for (std::size_t j = 0; j < 3; ++j) {
            const Vec3 edgeB = b[(j + 1) % 3] - b[j];
            const Vec3 axis = Cross(edgeA, edgeB);
            const double length = Length(axis);
            if (length > 1.0e-6 * Length(edgeA) * Length(edgeB) && depth(axis * (1.0 / length)) <= tolerance) {
                return std::nullopt;
            }
        }
    }
    return depthA < depthB ? normalB : normalA;
}

double Squared(const Vec3& v) { return Dot(v, v); }

/// From the point to the nearest place of the triangle.
double DistanceTo(const Triangle& t, const Vec3& p) {
    const Vec3 normal = NormalOf(t);
    bool above = true; // Within the triangle, seen along its normal
    double nearest = kFar;
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 edge = t[(i + 1) % 3] - t[i];
        const Vec3 way = p - t[i];
        above = above && Dot(Cross(edge, way), normal) >= 0.0;
        const double along = std::clamp(Dot(way, edge) / std::max(Squared(edge), 1.0e-24), 0.0, 1.0);
        nearest = std::min(nearest, Length(way - edge * along));
    }
    return above ? std::abs(Dot(p - t[0], normal)) : nearest;
}

Vec3 NearestIn(const Triangle& t, const Vec3& p) {
    const Vec3 normal = NormalOf(t);
    bool above = Squared(normal) > 0.0;
    Vec3 nearest = t[0];
    double least = kFar;
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 edge = t[(i + 1) % 3] - t[i];
        const Vec3 way = p - t[i];
        above = above && Dot(Cross(edge, way), normal) >= 0.0;
        const Vec3 at = t[i] + edge * std::clamp(Dot(way, edge) / std::max(Squared(edge), 1.0e-24), 0.0, 1.0);
        if (const double distance = Squared(p - at); distance < least) {
            least = distance;
            nearest = at;
        }
    }
    return above ? p - normal * Dot(p - t[0], normal) : nearest;
}

/// The nearest places of two straight lines between their ends.
std::pair<Vec3, Vec3> NearestOf(const Vec3& a, const Vec3& toA, const Vec3& b, const Vec3& toB) {
    const Vec3 u = toA - a;
    const Vec3 v = toB - b;
    const Vec3 w = a - b;
    const double uu = std::max(Squared(u), 1.0e-24);
    const double vv = std::max(Squared(v), 1.0e-24);
    const double uv = Dot(u, v);
    const double scale = uu * vv - uv * uv;
    double s = scale > 1.0e-12 * uu * vv ? std::clamp((uv * Dot(v, w) - vv * Dot(u, w)) / scale, 0.0, 1.0) : 0.0;
    const double t = std::clamp((uv * s + Dot(v, w)) / vv, 0.0, 1.0);
    s = std::clamp((uv * t - Dot(u, w)) / uu, 0.0, 1.0);
    return {a + u * s, b + v * t};
}

/// Where the line between two points goes through the triangle.
std::optional<Vec3> Meets(const Vec3& from, const Vec3& to, const Triangle& t) {
    const Vec3 normal = NormalOf(t);
    const double before = Dot(from - t[0], normal);
    const double after = Dot(to - t[0], normal);
    if (before * after > 0.0 || before == after) {
        return std::nullopt;
    }
    const Vec3 at = from + (to - from) * (before / (before - after));
    for (std::size_t i = 0; i < 3; ++i) {
        if (Dot(Cross(t[(i + 1) % 3] - t[i], at - t[i]), normal) < 0.0) {
            return std::nullopt;
        }
    }
    return at;
}

SurfaceGap GapOf(const Triangle& a, const Triangle& b) {
    SurfaceGap gap{kFar};
    const auto use = [&](const Vec3& atA, const Vec3& atB) {
        if (const double distance = Length(atA - atB); distance < gap.distance) {
            gap = {distance, atA, atB};
        }
    };
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3& nextA = a[(i + 1) % 3];
        const Vec3& nextB = b[(i + 1) % 3];
        if (const auto at = Meets(a[i], nextA, b)) {
            return {0.0, *at, *at};
        }
        if (const auto at = Meets(b[i], nextB, a)) {
            return {0.0, *at, *at};
        }
        use(a[i], NearestIn(b, a[i]));
        use(NearestIn(a, b[i]), b[i]);
        for (std::size_t j = 0; j < 3; ++j) {
            const auto [atA, atB] = NearestOf(a[i], nextA, b[j], b[(j + 1) % 3]);
            use(atA, atB);
        }
    }
    return gap;
}

/// How far two boxes are apart, or less.
double Between(const Box& a, const Box& b) {
    const Vec3 way{std::max({0.0, a.min.x - b.max.x, b.min.x - a.max.x}), std::max({0.0, a.min.y - b.max.y, b.min.y - a.max.y}),
                   std::max({0.0, a.min.z - b.max.z, b.min.z - a.max.z})};
    return Length(way);
}

/// True when the half line from `p` goes through the triangle.
bool Pierces(const Vec3& p, const Vec3& direction, const Triangle& t) {
    const Vec3 u = t[1] - t[0];
    const Vec3 v = t[2] - t[0];
    const Vec3 h = Cross(direction, v);
    const double scale = Dot(u, h);
    if (std::abs(scale) < 1.0e-14) {
        return false;
    }
    const Vec3 way = p - t[0];
    const double a = Dot(way, h) / scale;
    const Vec3 q = Cross(way, u);
    const double b = Dot(direction, q) / scale;
    return a >= 0.0 && b >= 0.0 && a + b <= 1.0 && Dot(v, q) / scale > 0.0;
}

/// The same for a box, which may say yes too often.
bool Pierces(const Vec3& p, const Vec3& direction, const Box& box) {
    double from = 0.0;
    double to = kFar;
    for (const auto& [at, way, low, high] : {std::array{p.x, direction.x, box.min.x, box.max.x},
                                             std::array{p.y, direction.y, box.min.y, box.max.y},
                                             std::array{p.z, direction.z, box.min.z, box.max.z}}) {
        const double first = (low - 1.0e-9 - at) / way; // No direction here has a 0.
        const double second = (high + 1.0e-9 - at) / way;
        from = std::max(from, std::min(first, second));
        to = std::min(to, std::max(first, second));
    }
    return from <= to;
}

bool Near(const Vec3& p, const Box& box, double distance) {
    return p.x > box.min.x - distance && p.x < box.max.x + distance && p.y > box.min.y - distance &&
           p.y < box.max.y + distance && p.z > box.min.z - distance && p.z < box.max.z + distance;
}

/// A place on a face, with its normal.
struct Sample {
    Vec3 point;
    Vec3 normal;
};

} // namespace

struct ContactSurface::Data {
    std::vector<Triangle> triangles;
    std::vector<Node> nodes;
    std::vector<Sample> samples; // The middle of the largest triangles of each face
    double sag = 0.0; // How far the triangles are from the real surface

    /// Runs `use` on every triangle in the boxes that `enters` lets through, until it returns true.
    template <typename Enters, typename Use>
    bool Walk(const Enters& enters, const Use& use) const {
        std::vector<int> open{0};
        while (!open.empty()) {
            const Node& node = nodes[static_cast<std::size_t>(open.back())];
            open.pop_back();
            if (!enters(node.box)) {
                continue;
            }
            if (node.count == 0) {
                open.push_back(node.first);
                open.push_back(node.first + 1);
                continue;
            }
            for (int i = node.first; i < node.first + node.count; ++i) {
                if (use(triangles[static_cast<std::size_t>(i)])) {
                    return true;
                }
            }
        }
        return false;
    }

    /// True when the point is inside the part, and farther than this from its surface.
    [[nodiscard]] bool IsDeepInside(const Vec3& p, double distance) const {
        if (!Near(p, nodes.front().box, -distance) ||
            Walk([&](const Box& box) { return Near(p, box, distance); },
                 [&](const Triangle& t) { return DistanceTo(t, p) <= distance; })) {
            return false;
        }
        // A line may run through an edge and count it twice, so most of three decide.
        int votes = 0;
        for (const Vec3 direction : {Vec3{0.8712, 0.3361, 0.3578}, Vec3{-0.2913, 0.9017, 0.3194}, Vec3{0.3337, -0.2841, 0.8988}}) {
            int crossed = 0;
            Walk([&](const Box& box) { return Pierces(p, direction, box); },
                 [&](const Triangle& t) {
                     crossed += Pierces(p, direction, t) ? 1 : 0;
                     return false;
                 });
            votes += crossed % 2;
        }
        return votes >= 2;
    }

    void Build(int node, int first, int count) {
        Box box;
        Box centers;
        for (int i = first; i < first + count; ++i) {
            for (const auto& p : triangles[static_cast<std::size_t>(i)]) {
                box.Add(p);
            }
            centers.Add(CenterOf(triangles[static_cast<std::size_t>(i)]));
        }
        nodes[static_cast<std::size_t>(node)] = {box, first, count};
        if (count <= 4) {
            return;
        }
        const Vec3 size = centers.max - centers.min;
        const auto place = [&](const Triangle& t) {
            const Vec3 c = CenterOf(t);
            return size.x >= size.y && size.x >= size.z ? c.x : size.y >= size.z ? c.y : c.z;
        };
        const auto begin = triangles.begin() + first;
        const int half = count / 2;
        std::nth_element(begin, begin + half, begin + count,
                         [&](const Triangle& a, const Triangle& b) { return place(a) < place(b); });
        const int left = static_cast<int>(nodes.size());
        nodes.resize(nodes.size() + 2);
        nodes[static_cast<std::size_t>(node)].first = left;
        nodes[static_cast<std::size_t>(node)].count = 0;
        Build(left, first, half);
        Build(left + 1, first + half, count - half);
    }
};

ContactSurface::ContactSurface(std::unique_ptr<const Data> data) : data_(std::move(data)) {}
ContactSurface::~ContactSurface() = default;

double ContactSurface::Thickness() const {
    const Vec3 size = data_->nodes.front().box.max - data_->nodes.front().box.min;
    return std::min({size.x, size.y, size.z});
}

kernel::BoundingBox ContactSurface::Bounds() const {
    const auto& box = data_->nodes.front().box;
    return {box.min, box.max};
}

double ContactSurface::Deviation() const {
    return data_->sag;
}

std::vector<Vec3> ContactSurface::Directions() const {
    std::vector<std::pair<Vec3, double>> found; // With the area that looks there
    for (const auto& t : data_->triangles) {
        const Vec3 normal = NormalOf(t);
        const double area = Length(Cross(t[1] - t[0], t[2] - t[0]));
        const auto same = std::find_if(found.begin(), found.end(), [&](const auto& other) { return std::abs(Dot(other.first, normal)) > 0.9998; });
        if (same != found.end()) {
            same->second += area;
        } else if (area > 0.0 && found.size() < 200) { // Round faces look everywhere.
            found.emplace_back(normal, area);
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<Vec3> out;
    for (const auto& [normal, area] : found) {
        out.push_back(normal);
    }
    return out;
}

kernel::Result<std::shared_ptr<const ContactSurface>> ContactSurface::Make(const kernel::Shape& shape) {
    using Out = kernel::Result<std::shared_ptr<const ContactSurface>>;
    if (shape.IsNull()) {
        return Out::Failure("The part is empty");
    }
    try {
        // The triangles that are drawn belong to the original and stay as they are.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(kernel::OcctShape(shape), true, false).Shape();
        const auto bounds = kernel::KernelAdapter::ComputeBoundingBox(shape);
        const double size = bounds ? Length(bounds.value.max - bounds.value.min) : 100.0;
        auto data = std::make_unique<Data>();
        data->sag = std::clamp(0.0005 * size, 0.005, 0.1);
        const BRepMesh_IncrementalMesh mesh(copy, data->sag, false, 0.3, true);
        for (TopExp_Explorer face(copy, TopAbs_FACE); face.More(); face.Next()) {
            TopLoc_Location place;
            const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(face.Current()), place);
            if (triangles.IsNull()) {
                continue;
            }
            const gp_Trsf& motion = place.Transformation();
            const auto start = static_cast<std::ptrdiff_t>(data->triangles.size());
            for (int i = 1; i <= triangles->NbTriangles(); ++i) {
                std::array<int, 3> corner{};
                triangles->Triangle(i).Get(corner[0], corner[1], corner[2]);
                Triangle out;
                for (std::size_t k = 0; k < 3; ++k) {
                    const gp_Pnt p = triangles->Node(corner[k]).Transformed(motion);
                    out[k] = {p.X(), p.Y(), p.Z()};
                }
                data->triangles.push_back(out);
            }
            std::vector<Triangle> largest(data->triangles.begin() + start, data->triangles.end());
            const auto area = [](const Triangle& t) { return Squared(Cross(t[1] - t[0], t[2] - t[0])); };
            const auto count = std::min<std::ptrdiff_t>(4, std::ssize(largest));
            std::partial_sort(largest.begin(), largest.begin() + count, largest.end(),
                              [&](const Triangle& a, const Triangle& b) { return area(a) > area(b); });
            for (auto t = largest.begin(); t != largest.begin() + count; ++t) {
                data->samples.push_back({CenterOf(*t), NormalOf(*t)});
            }
        }
        if (data->triangles.empty()) {
            return Out::Failure("The part has no faces");
        }
        data->nodes.resize(1);
        data->Build(0, 0, static_cast<int>(data->triangles.size()));
        return Out::Success(std::make_shared<const ContactSurface>(std::move(data)));
    } catch (const Standard_Failure& ex) {
        return Out::Failure(std::string("The surface of the part cannot be read: ") + (ex.what() ? ex.what() : "geometry kernel error"));
    }
}

std::optional<Vec3> FindOverlap(const ContactSurface& a, const Plane3& placeA, const ContactSurface& b, const Plane3& placeB) {
    const auto& left = *a.data_;
    const auto& right = *b.data_;
    const double tolerance = left.sag + right.sag + 0.005;
    const Motion motion = Between(placeB, placeA);
    const Motion toModel{placeA.xDir, Cross(placeA.normal, placeA.xDir), placeA.normal, {}};
    if (Apart(left.nodes.front().box, motion(right.nodes.front().box), 0.0)) {
        return std::nullopt;
    }
    std::vector<std::pair<int, int>> open{{0, 0}};
    while (!open.empty()) {
        const auto [i, j] = open.back();
        open.pop_back();
        const Node& nodeA = left.nodes[static_cast<std::size_t>(i)];
        const Node& nodeB = right.nodes[static_cast<std::size_t>(j)];
        // A flat face has a thin box, so boxes may only just meet here. The triangles decide.
        if (Apart(nodeA.box, motion(nodeB.box), 0.0)) {
            continue;
        }
        if (nodeA.count > 0 && nodeB.count > 0) {
            for (int n = nodeB.first; n < nodeB.first + nodeB.count; ++n) {
                Triangle moved = right.triangles[static_cast<std::size_t>(n)];
                for (auto& p : moved) {
                    p = motion(p);
                }
                for (int m = nodeA.first; m < nodeA.first + nodeA.count; ++m) {
                    if (const auto normal = Crossing(left.triangles[static_cast<std::size_t>(m)], moved, tolerance)) {
                        return toModel.Turn(*normal);
                    }
                }
            }
            continue;
        }
        const bool splitA = nodeB.count > 0 ||
                            (nodeA.count == 0 && Length(nodeA.box.max - nodeA.box.min) > Length(nodeB.box.max - nodeB.box.min));
        for (const int child : {0, 1}) {
            splitA ? open.emplace_back(nodeA.first + child, j) : open.emplace_back(i, nodeB.first + child);
        }
    }
    // Faces that lie on each other cross nowhere, also when the parts share the room behind them.
    for (const auto& sample : right.samples) {
        if (left.IsDeepInside(motion(sample.point), tolerance)) {
            return toModel.Turn(motion.Turn(sample.normal));
        }
    }
    const Motion back = Between(placeA, placeB);
    for (const auto& sample : left.samples) {
        if (right.IsDeepInside(back(sample.point), tolerance)) {
            return toModel.Turn(sample.normal);
        }
    }
    return std::nullopt;
}

std::optional<SurfaceGap> FindGap(const ContactSurface& a, const Plane3& placeA, const ContactSurface& b, const Plane3& placeB,
                                  double limit) {
    const auto& left = *a.data_;
    const auto& right = *b.data_;
    const Motion motion = Between(placeB, placeA);
    SurfaceGap best{limit};
    bool found = false;
    struct Pair {
        int a;
        int b;
        double apart;
    };
    std::vector<Pair> open{{0, 0, Between(left.nodes.front().box, motion(right.nodes.front().box))}};
    while (!open.empty()) {
        const Pair pair = open.back();
        open.pop_back();
        if (pair.apart > best.distance || (found && best.distance == 0.0)) {
            continue;
        }
        const Node& nodeA = left.nodes[static_cast<std::size_t>(pair.a)];
        const Node& nodeB = right.nodes[static_cast<std::size_t>(pair.b)];
        if (nodeA.count > 0 && nodeB.count > 0) {
            for (int n = nodeB.first; n < nodeB.first + nodeB.count; ++n) {
                Triangle moved = right.triangles[static_cast<std::size_t>(n)];
                for (auto& p : moved) {
                    p = motion(p);
                }
                for (int m = nodeA.first; m < nodeA.first + nodeA.count; ++m) {
                    if (const auto gap = GapOf(left.triangles[static_cast<std::size_t>(m)], moved); gap.distance <= best.distance) {
                        best = gap;
                        found = true;
                    }
                }
            }
            continue;
        }
        const bool splitA = nodeB.count > 0 ||
                            (nodeA.count == 0 && Length(nodeA.box.max - nodeA.box.min) > Length(nodeB.box.max - nodeB.box.min));
        std::array<Pair, 2> next{};
        for (int child = 0; child < 2; ++child) {
            Pair& one = next[static_cast<std::size_t>(child)];
            one.a = splitA ? nodeA.first + child : pair.a;
            one.b = splitA ? pair.b : nodeB.first + child;
            one.apart = Between(left.nodes[static_cast<std::size_t>(one.a)].box, motion(right.nodes[static_cast<std::size_t>(one.b)].box));
        }
        if (next[0].apart < next[1].apart) { // The nearer one goes first, which rules out more later.
            std::swap(next[0], next[1]);
        }
        open.insert(open.end(), next.begin(), next.end());
    }
    if (!found) {
        return std::nullopt;
    }
    const Motion toModel{placeA.xDir, Cross(placeA.normal, placeA.xDir), placeA.normal, placeA.origin};
    best.atA = toModel(best.atA);
    best.atB = toModel(best.atB);
    return best;
}

} // namespace spark3d::assembly
