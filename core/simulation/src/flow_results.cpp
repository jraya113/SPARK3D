#include "spark3d/simulation/flow_results.hpp"

#include "vec.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr double kMetersPerMm = 1.0e-3;

std::optional<std::string> TextOf(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/// The next numbers in a text, whatever stands between them.
class Numbers {
public:
    explicit Numbers(std::string_view text) : at_(text.data()), end_(text.data() + text.size()) {}

    std::optional<double> Next() {
        while (at_ != end_ && !(*at_ >= '0' && *at_ <= '9') && *at_ != '-') {
            ++at_;
        }
        double value = 0.0;
        const auto [stop, error] = std::from_chars(at_, end_, value);
        if (error == std::errc::invalid_argument || at_ == end_) {
            return std::nullopt;
        }
        at_ = stop;
        return value;
    }

private:
    const char* at_;
    const char* end_;
};

/// The values of "uniform ..." or "nonuniform List<...> n (...)" after a name, with `parts`
/// numbers for each of the `count` values.
std::optional<std::vector<double>> ValuesAfter(std::string_view text, std::string_view name, std::size_t parts, std::size_t count) {
    const auto start = text.find(name);
    if (start == std::string_view::npos) {
        return std::nullopt;
    }
    text.remove_prefix(start + name.size());
    text = text.substr(0, text.find(';'));
    std::vector<double> values;
    if (const auto list = text.find("nonuniform"); list != std::string_view::npos) {
        const auto open = text.find('>', list);
        if (open == std::string_view::npos) {
            return std::nullopt;
        }
        Numbers numbers(text.substr(open));
        const auto size = numbers.Next();
        if (!size || static_cast<std::size_t>(*size) != count) {
            return std::nullopt;
        }
        values.reserve(count * parts);
        while (values.size() < count * parts) {
            const auto value = numbers.Next();
            if (!value) {
                return std::nullopt;
            }
            values.push_back(*value);
        }
        return values;
    }
    Numbers numbers(text);
    values.resize(count * parts);
    for (std::size_t i = 0; i < parts; ++i) {
        const auto value = numbers.Next();
        if (!value) {
            return std::nullopt;
        }
        for (std::size_t k = i; k < values.size(); k += parts) {
            values[k] = *value;
        }
    }
    return values;
}

/// The part of a field file about one patch.
std::string_view PatchText(std::string_view text, const std::string& name) {
    const auto boundary = text.find("boundaryField");
    const auto start = boundary == std::string_view::npos ? boundary : text.find("\n    " + name + "\n", boundary);
    if (start == std::string_view::npos) {
        return {};
    }
    text.remove_prefix(start);
    return text.substr(0, text.find('}'));
}

/// The folder with the highest number, which is the last iteration.
std::pair<std::filesystem::path, int> LastTime(const std::filesystem::path& folder) {
    std::pair<std::filesystem::path, int> last{{}, 0};
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        const auto name = entry.path().filename().string();
        int time = 0;
        const auto [stop, error] = std::from_chars(name.data(), name.data() + name.size(), time);
        if (error == std::errc() && stop == name.data() + name.size() && time > last.second) {
            last = {entry.path(), time};
        }
    }
    return last;
}

Vec3 At(const std::vector<Vec3>& v, int i) {
    return v[static_cast<std::size_t>(i)];
}

Vec3 MiddleOf(const FlowMesh& mesh, const std::array<int, 4>& t) {
    Vec3 middle;
    for (const int n : t) {
        middle = Plus(middle, Times(At(mesh.nodes, n), 0.25));
    }
    return middle;
}

/// The results as OpenFOAM has them, for each cell.
struct Fields {
    std::vector<double> velocity; // Three for each cell
    std::vector<double> pressure; // Divided by the density
    std::string flows;            // The files, for their values at the boundary
    std::string eddies;           // Empty without turbulence
    int time = 0;

    [[nodiscard]] Vec3 Speed(std::size_t cell) const { return {velocity[3 * cell], velocity[3 * cell + 1], velocity[3 * cell + 2]}; }
};

kernel::Result<Fields> ReadFields(const std::filesystem::path& folder, const FlowMesh& mesh) {
    using Out = kernel::Result<Fields>;
    const auto [last, time] = LastTime(folder);
    const auto speeds = TextOf(last / "U");
    const auto pressures = TextOf(last / "p");
    auto flows = TextOf(last / "phi");
    if (time == 0 || !speeds || !pressures || !flows) {
        return Out::Failure("OpenFOAM wrote no results");
    }
    auto u = ValuesAfter(*speeds, "internalField", 3, mesh.cellCount);
    auto p = ValuesAfter(*pressures, "internalField", 1, mesh.cellCount);
    if (!u || !p) {
        return Out::Failure("The results of OpenFOAM could not be read");
    }
    return Out::Success({std::move(*u), std::move(*p), std::move(*flows), TextOf(last / "nut").value_or(""), time});
}

/// The outward area of a face between or at cells, in mm2.
Vec3 AreaOf(const FlowMesh& mesh, const FlowMesh::Face& face) {
    const Vec3 a = At(mesh.nodes, face.nodes[0]);
    const Vec3 c = At(mesh.nodes, face.nodes[2]);
    Vec3 area = Times(Cross(Minus(At(mesh.nodes, face.nodes[1]), a), Minus(c, a)), 0.5);
    if (face.nodes[3] >= 0) {
        area = Plus(area, Times(Cross(Minus(c, a), Minus(At(mesh.nodes, face.nodes[3]), a)), 0.5));
    }
    return area;
}

kernel::Result<FlowTotals> TotalsOf(const Fields& fields, const FlowMesh& mesh, const FlowCase& flow) {
    using Out = kernel::Result<FlowTotals>;
    std::vector<Vec3> middles(mesh.cellCount);
    std::vector<double> volumes(mesh.cellCount, 0.0);
    for (std::size_t i = 0; i < mesh.tetrahedra.size(); ++i) {
        const auto& t = mesh.tetrahedra[i];
        const auto cell = static_cast<std::size_t>(mesh.cellOf[i]);
        const Vec3 a = At(mesh.nodes, t[0]);
        const double volume = std::abs(
            Dot(Cross(Minus(At(mesh.nodes, t[1]), a), Minus(At(mesh.nodes, t[2]), a)), Minus(At(mesh.nodes, t[3]), a)));
        middles[cell] = Plus(middles[cell], Times(MiddleOf(mesh, t), volume));
        volumes[cell] += volume;
    }
    FlowTotals out;
    out.iterations = fields.time;
    constexpr double kSquareMeters = kMetersPerMm * kMetersPerMm; // From mm2
    for (const auto& patch : mesh.patches) {
        if (patch.faceCount == 0) {
            continue;
        }
        if (patch.kind == FlowBoundary::Wall) {
            // The extra viscosity at the wall from the turbulence
            const auto eddies = ValuesAfter(PatchText(fields.eddies, patch.name), "value", 1, patch.faceCount);
            for (std::size_t i = 0; i < patch.faceCount; ++i) {
                const auto& face = mesh.faces[patch.firstFace + i];
                const auto cell = static_cast<std::size_t>(face.owner);
                const Vec3 area = Times(AreaOf(mesh, face), kSquareMeters);
                const Vec3 normal = Unit(area);
                const Vec3 middle = Times(middles[cell], 1.0 / std::max(volumes[cell], 1.0e-300));
                const double away = Dot(Minus(At(mesh.nodes, face.nodes[0]), middle), normal) * kMetersPerMm;
                Vec3 speed = fields.Speed(cell);
                speed = Minus(speed, Times(normal, Dot(speed, normal)));
                out.pressureForce = Plus(out.pressureForce, Times(area, fields.pressure[cell] * flow.density));
                if (away > 0.0) {
                    const double viscosity = flow.viscosity + (eddies ? flow.density * (*eddies)[i] : 0.0);
                    out.frictionForce = Plus(out.frictionForce, Times(speed, viscosity * Length(area) / away));
                }
            }
        }
        if (patch.kind == FlowBoundary::Opening) {
            const auto flux = ValuesAfter(PatchText(fields.flows, patch.name), "value", 1, patch.faceCount);
            if (!flux) {
                return Out::Failure("The flow through an opening could not be read");
            }
            FlowTotals::Opening opening{patch.loadId, 0.0, 0.0};
            double whole = 0.0;
            for (std::size_t i = 0; i < patch.faceCount; ++i) {
                const auto& face = mesh.faces[patch.firstFace + i];
                const double size = Length(AreaOf(mesh, face));
                opening.flow -= (*flux)[i];
                opening.pressure += size * fields.pressure[static_cast<std::size_t>(face.owner)] * flow.density;
                whole += size;
            }
            opening.pressure /= std::max(whole, 1.0e-30);
            out.openings.push_back(opening);
        }
    }
    return Out::Success(std::move(out));
}

/// Finds the tetrahedron at a place.
class Locator {
public:
    explicit Locator(const FlowMesh& mesh) : mesh_(mesh) {
        // A tree, because the cells near a body are far smaller than those around them.
        order_.resize(mesh.tetrahedra.size());
        boxes_.resize(mesh.tetrahedra.size());
        for (std::size_t i = 0; i < order_.size(); ++i) {
            order_[i] = static_cast<std::uint32_t>(i);
            Box box;
            for (const int n : mesh.tetrahedra[i]) {
                box.Add(At(mesh.nodes, n));
            }
            boxes_[i] = box;
        }
        if (!order_.empty()) {
            Build(0, order_.size());
        }
    }

    struct Hit {
        std::array<int, 4> nodes{};
        std::array<double, 4> weights{};
    };

    [[nodiscard]] std::optional<Hit> Find(const Vec3& p) const {
        if (tree_.empty()) {
            return std::nullopt;
        }
        std::vector<std::size_t> open{0};
        while (!open.empty()) {
            const Branch branch = tree_[open.back()];
            const std::size_t self = open.back();
            open.pop_back();
            if (!branch.box.Holds(p)) {
                continue;
            }
            if (branch.right != 0) {
                open.push_back(branch.right);
                open.push_back(self + 1);
                continue;
            }
            for (std::size_t i = branch.first; i < branch.last; ++i) {
                if (boxes_[order_[i]].Holds(p)) {
                    if (const auto hit = Inside(mesh_.tetrahedra[order_[i]], p)) {
                        return hit;
                    }
                }
            }
        }
        return std::nullopt;
    }

private:
    struct Box {
        Vec3 low{1.0e30, 1.0e30, 1.0e30};
        Vec3 high{-1.0e30, -1.0e30, -1.0e30};
        void Add(const Vec3& p) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        [[nodiscard]] bool Holds(const Vec3& p) const {
            return p.x >= low.x && p.y >= low.y && p.z >= low.z && p.x <= high.x && p.y <= high.y && p.z <= high.z;
        }
    };
    struct Branch {
        Box box;
        std::size_t first = 0;
        std::size_t last = 0;
        std::size_t right = 0; // The left one comes next. 0 at a leaf
    };

    void Build(std::size_t first, std::size_t last) {
        const std::size_t self = tree_.size();
        Box box;
        for (std::size_t i = first; i < last; ++i) {
            box.Add(boxes_[order_[i]].low);
            box.Add(boxes_[order_[i]].high);
        }
        tree_.push_back({box, first, last, 0});
        if (last - first <= 8) {
            return;
        }
        const Vec3 size = Minus(box.high, box.low);
        const std::size_t axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
        const auto middle = [&](std::uint32_t t) { return Values(boxes_[t].low)[axis] + Values(boxes_[t].high)[axis]; };
        const std::size_t half = (first + last) / 2;
        const auto at = [this](std::size_t i) { return order_.begin() + static_cast<std::ptrdiff_t>(i); };
        std::nth_element(at(first), at(half), at(last), [&](auto a, auto b) { return middle(a) < middle(b); });
        Build(first, half);
        tree_[self].right = tree_.size();
        Build(half, last);
    }

    std::optional<Hit> Inside(const std::array<int, 4>& t, const Vec3& p) const {
        const Vec3 a = At(mesh_.nodes, t[0]);
        const Vec3 u = Minus(At(mesh_.nodes, t[1]), a);
        const Vec3 v = Minus(At(mesh_.nodes, t[2]), a);
        const Vec3 w = Minus(At(mesh_.nodes, t[3]), a);
        const Vec3 q = Minus(p, a);
        const double whole = Dot(Cross(u, v), w);
        if (whole == 0.0) {
            return std::nullopt;
        }
        Hit hit{t, {}};
        hit.weights[1] = Dot(Cross(q, v), w) / whole;
        hit.weights[2] = Dot(Cross(u, q), w) / whole;
        hit.weights[3] = Dot(Cross(u, v), q) / whole;
        hit.weights[0] = 1.0 - hit.weights[1] - hit.weights[2] - hit.weights[3];
        const double least = *std::min_element(hit.weights.begin(), hit.weights.end());
        return least < -1.0e-9 ? std::nullopt : std::optional(hit);
    }

    const FlowMesh& mesh_;
    std::vector<std::uint32_t> order_;
    std::vector<Box> boxes_;
    std::vector<Branch> tree_;
};

} // namespace

kernel::Result<FlowTotals> ReadFlowTotals(const std::filesystem::path& folder, const FlowMesh& mesh, const FlowCase& flow) {
    const auto fields = ReadFields(folder, mesh);
    return fields ? TotalsOf(fields.value, mesh, flow) : kernel::Result<FlowTotals>::Failure(fields.error);
}

kernel::Result<FlowResult> ReadFlow(const std::filesystem::path& folder, FlowMesh mesh, const FlowCase& flow) {
    using Out = kernel::Result<FlowResult>;
    const auto fields = ReadFields(folder, mesh);
    if (!fields) {
        return Out::Failure(fields.error);
    }
    auto totals = TotalsOf(fields.value, mesh, flow);
    if (!totals) {
        return Out::Failure(totals.error);
    }
    FlowResult out;
    out.totals = std::move(totals.value);
    out.turbulent = flow.turbulent;
    // From the middles of the cells to the nodes, where the nearest cells count most.
    out.velocity.assign(mesh.nodes.size(), {});
    out.pressure.assign(mesh.nodes.size(), 0.0);
    std::vector<double> weights(mesh.nodes.size(), 0.0);
    for (std::size_t i = 0; i < mesh.tetrahedra.size(); ++i) {
        const auto cell = static_cast<std::size_t>(mesh.cellOf[i]);
        const Vec3 middle = MiddleOf(mesh, mesh.tetrahedra[i]);
        for (const int n : mesh.tetrahedra[i]) {
            const auto at = static_cast<std::size_t>(n);
            const double weight = 1.0 / std::max(Length(Minus(middle, mesh.nodes[at])), 1.0e-12);
            weights[at] += weight;
            out.velocity[at] = Plus(out.velocity[at], Times(fields.value.Speed(cell), weight));
            out.pressure[at] += weight * fields.value.pressure[cell] * flow.density;
        }
    }
    for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
        if (weights[n] > 0.0) {
            out.velocity[n] = Times(out.velocity[n], 1.0 / weights[n]);
            out.pressure[n] /= weights[n];
        }
    }
    for (const auto& patch : mesh.patches) {
        for (const auto& t : patch.triangles) {
            for (const int n : t) {
                if (patch.kind == FlowBoundary::Wall) {
                    out.velocity[static_cast<std::size_t>(n)] = {}; // The fluid sticks to the wall.
                }
            }
        }
    }
    out.mesh = std::move(mesh);
    return Out::Success(std::move(out));
}

bool SameTotals(const FlowTotals& a, const FlowTotals& b) {
    constexpr double kSame = 0.005;
    const auto near = [](double u, double v, double whole) { return std::abs(u - v) <= kSame * whole; };
    const Vec3 forceA = Plus(a.pressureForce, a.frictionForce);
    const Vec3 forceB = Plus(b.pressureForce, b.frictionForce);
    if (a.openings.size() != b.openings.size()) {
        return false;
    }
    if (a.openings.empty()) {
        return Length(Minus(forceA, forceB)) <= kSame * Length(forceB);
    }
    double flow = 0.0;
    double pressure = 0.0;
    for (const auto& o : b.openings) {
        flow = std::max(flow, std::abs(o.flow));
        pressure = std::max(pressure, std::abs(o.pressure));
    }
    for (std::size_t i = 0; i < a.openings.size(); ++i) {
        if (!near(a.openings[i].flow, b.openings[i].flow, flow) || !near(a.openings[i].pressure, b.openings[i].pressure, pressure)) {
            return false;
        }
    }
    return true;
}

ColoredSurface SliceFlow(const FlowMesh& mesh, const std::vector<double>& values, const kernel::Plane3& plane) {
    ColoredSurface out;
    if (values.size() != mesh.nodes.size()) {
        return out;
    }
    const Vec3 normal = Unit(plane.normal);
    std::vector<double> heights(mesh.nodes.size());
    for (std::size_t i = 0; i < heights.size(); ++i) {
        heights[i] = Dot(Minus(mesh.nodes[i], plane.origin), normal);
        if (heights[i] == 0.0) {
            heights[i] = 1.0e-9; // A node is always on one side.
        }
    }
    std::unordered_map<std::uint64_t, int> points; // By the edge that the plane cuts
    const auto cut = [&](int a, int b) {
        const auto lo = static_cast<std::size_t>(std::min(a, b));
        const auto hi = static_cast<std::size_t>(std::max(a, b));
        const auto [it, isNew] = points.try_emplace((static_cast<std::uint64_t>(lo) << 32U) | hi, static_cast<int>(out.points.size()));
        if (isNew) {
            const double part = heights[lo] / (heights[lo] - heights[hi]);
            out.points.push_back(Plus(mesh.nodes[lo], Times(Minus(mesh.nodes[hi], mesh.nodes[lo]), part)));
            out.values.push_back(values[lo] + part * (values[hi] - values[lo]));
        }
        return it->second;
    };
    for (const auto& t : mesh.tetrahedra) {
        std::array<int, 4> above{};
        std::array<int, 4> below{};
        std::size_t up = 0;
        std::size_t down = 0;
        for (const int n : t) {
            if (heights[static_cast<std::size_t>(n)] > 0.0) {
                above[up++] = n;
            } else {
                below[down++] = n;
            }
        }
        if (up == 1 || down == 1) {
            const int tip = up == 1 ? above[0] : below[0];
            const auto& rest = up == 1 ? below : above;
            out.triangles.push_back({cut(tip, rest[0]), cut(tip, rest[1]), cut(tip, rest[2])});
        } else if (up == 2) {
            const int a = cut(above[0], below[0]);
            const int b = cut(above[0], below[1]);
            const int c = cut(above[1], below[1]);
            const int d = cut(above[1], below[0]);
            out.triangles.push_back({a, b, c});
            out.triangles.push_back({a, c, d});
        }
    }
    return out;
}

ColoredSurface ClipTo(const ColoredSurface& surface, const kernel::BoundingBox& box) {
    // The distance of a point from each side of the box, positive inside
    const auto inside = [&box](const Vec3& p, int side) {
        switch (side) {
        case 0: return p.x - box.min.x;
        case 1: return box.max.x - p.x;
        case 2: return p.y - box.min.y;
        case 3: return box.max.y - p.y;
        case 4: return p.z - box.min.z;
        default: return box.max.z - p.z;
        }
    };
    struct Corner {
        Vec3 at;
        double value = 0.0;
        int old = -1; // The point of `surface`, or -1 for a new one at the edge of the box
    };
    ColoredSurface out;
    std::vector<int> place(surface.points.size(), -1);
    const auto keep = [&](const Corner& c) {
        if (c.old >= 0 && place[static_cast<std::size_t>(c.old)] >= 0) {
            return place[static_cast<std::size_t>(c.old)];
        }
        const int index = static_cast<int>(out.points.size());
        out.points.push_back(c.at);
        out.values.push_back(c.value);
        if (c.old >= 0) {
            place[static_cast<std::size_t>(c.old)] = index;
        }
        return index;
    };
    std::vector<Corner> corners;
    std::vector<Corner> next;
    for (const auto& t : surface.triangles) {
        corners.clear();
        for (const int n : t) {
            corners.push_back({At(surface.points, n), surface.values[static_cast<std::size_t>(n)], n});
        }
        for (int side = 0; side < 6 && !corners.empty(); ++side) {
            next.clear();
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const Corner& a = corners[i];
                const Corner& b = corners[(i + 1) % corners.size()];
                const double da = inside(a.at, side);
                const double db = inside(b.at, side);
                if (da >= 0.0) {
                    next.push_back(a);
                }
                if ((da >= 0.0) != (db >= 0.0)) {
                    const double part = da / (da - db);
                    next.push_back({Plus(a.at, Times(Minus(b.at, a.at), part)), a.value + part * (b.value - a.value), -1});
                }
            }
            corners.swap(next);
        }
        if (corners.size() < 3) {
            continue;
        }
        const int first = keep(corners[0]);
        int before = keep(corners[1]);
        for (std::size_t i = 2; i < corners.size(); ++i) {
            const int now = keep(corners[i]);
            out.triangles.push_back({first, before, now});
            before = now;
        }
    }
    return out;
}

std::vector<FlowLine> ClipTo(const std::vector<FlowLine>& lines, const kernel::BoundingBox& box) {
    std::vector<FlowLine> out;
    for (const auto& line : lines) {
        FlowLine part;
        const auto finish = [&]() {
            if (part.points.size() > 1) {
                out.push_back(std::move(part));
            }
            part = {};
        };
        for (std::size_t i = 0; i < line.points.size(); ++i) {
            const Vec3& p = line.points[i];
            if (p.x < box.min.x || p.x > box.max.x || p.y < box.min.y || p.y > box.max.y || p.z < box.min.z || p.z > box.max.z) {
                finish();
                continue;
            }
            part.points.push_back(p);
            part.speeds.push_back(line.speeds[i]);
            part.pressures.push_back(line.pressures[i]);
        }
        finish();
    }
    return out;
}

std::vector<FlowLine> FlowLines(const FlowResult& result, const std::vector<Vec3>& starts) {
    const Locator locator(result.mesh);
    Vec3 low{1.0e30, 1.0e30, 1.0e30};
    Vec3 high{-1.0e30, -1.0e30, -1.0e30};
    for (const auto& n : result.mesh.nodes) {
        low = {std::min(low.x, n.x), std::min(low.y, n.y), std::min(low.z, n.z)};
        high = {std::max(high.x, n.x), std::max(high.y, n.y), std::max(high.z, n.z)};
    }
    const double extent = Length(Minus(high, low));
    double fastest = 0.0;
    for (const auto& v : result.velocity) {
        fastest = std::max(fastest, Length(v));
    }
    struct Here {
        Vec3 speed;
        double pressure = 0.0;
        double step = 0.0; // Suits the size of the cell
    };
    const auto look = [&](const Vec3& p) -> std::optional<Here> {
        const auto hit = locator.Find(p);
        if (!hit) {
            return std::nullopt;
        }
        Here here;
        double volume = 0.0;
        for (std::size_t k = 0; k < 4; ++k) {
            here.speed = Plus(here.speed, Times(At(result.velocity, hit->nodes[k]), hit->weights[k]));
            here.pressure += result.pressure[static_cast<std::size_t>(hit->nodes[k])] * hit->weights[k];
        }
        const Vec3 a = At(result.mesh.nodes, hit->nodes[0]);
        volume = std::abs(Dot(Cross(Minus(At(result.mesh.nodes, hit->nodes[1]), a), Minus(At(result.mesh.nodes, hit->nodes[2]), a)),
                              Minus(At(result.mesh.nodes, hit->nodes[3]), a)));
        here.step = std::clamp(0.4 * std::cbrt(volume), 1.0e-4 * extent, 1.0e-2 * extent);
        return here;
    };
    const auto follow = [&](Vec3 p, double way) {
        FlowLine line;
        double length = 0.0;
        for (int i = 0; i < 4000 && length < 4.0 * extent; ++i) {
            const auto here = look(p);
            if (!here) {
                break;
            }
            const double speed = Length(here->speed);
            line.points.push_back(p);
            line.speeds.push_back(speed);
            line.pressures.push_back(here->pressure);
            if (speed < 1.0e-4 * fastest) {
                break; // Stuck at a wall or in the middle of an eddy
            }
            const auto half = look(Plus(p, Times(here->speed, 0.5 * way * here->step / speed)));
            const Vec3 along = half && Length(half->speed) > 0.0 ? Unit(half->speed) : Unit(here->speed);
            p = Plus(p, Times(along, way * here->step));
            length += here->step;
        }
        return line;
    };
    std::vector<FlowLine> lines;
    for (const auto& start : starts) {
        FlowLine line = follow(start, -1.0);
        std::reverse(line.points.begin(), line.points.end());
        std::reverse(line.speeds.begin(), line.speeds.end());
        std::reverse(line.pressures.begin(), line.pressures.end());
        const FlowLine ahead = follow(start, 1.0);
        if (!line.points.empty() && !ahead.points.empty()) {
            line.points.pop_back(); // The start is in both.
            line.speeds.pop_back();
            line.pressures.pop_back();
        }
        line.points.insert(line.points.end(), ahead.points.begin(), ahead.points.end());
        line.speeds.insert(line.speeds.end(), ahead.speeds.begin(), ahead.speeds.end());
        line.pressures.insert(line.pressures.end(), ahead.pressures.begin(), ahead.pressures.end());
        if (line.points.size() > 1) {
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

std::vector<Vec3> LineStarts(const FlowResult& result, int count) {
    // Even steps through the area of the triangles spread the places evenly, and the same way
    // every time.
    const auto spread = [&](const std::vector<std::array<int, 3>>& triangles, double shift, int number, std::vector<Vec3>& out) {
        double all = 0.0;
        const auto area = [&](const std::array<int, 3>& t) {
            const Vec3 a = At(result.mesh.nodes, t[0]);
            return 0.5 * Length(Cross(Minus(At(result.mesh.nodes, t[1]), a), Minus(At(result.mesh.nodes, t[2]), a)));
        };
        for (const auto& t : triangles) {
            all += area(t);
        }
        double passed = 0.0;
        double next = 0.5 * all / number;
        for (const auto& t : triangles) {
            passed += area(t);
            const Vec3 a = At(result.mesh.nodes, t[0]);
            const Vec3 b = At(result.mesh.nodes, t[1]);
            const Vec3 c = At(result.mesh.nodes, t[2]);
            const Vec3 outward = Unit(Cross(Minus(b, a), Minus(c, a)));
            while (next < passed) {
                out.push_back(Plus(Times(Plus(Plus(a, b), c), 1.0 / 3.0), Times(outward, shift)));
                next += all / number;
            }
        }
    };
    std::vector<Vec3> starts;
    int inlets = 0;
    const auto comesIn = [&](const FlowMesh::Patch& patch) {
        return std::any_of(result.totals.openings.begin(), result.totals.openings.end(),
                           [&](const auto& o) { return patch.kind == FlowBoundary::Opening && o.loadId == patch.loadId && o.flow > 0.0; });
    };
    for (const auto& patch : result.mesh.patches) {
        inlets += comesIn(patch) ? 1 : 0;
    }
    for (const auto& patch : result.mesh.patches) {
        if (comesIn(patch)) {
            spread(patch.triangles, -1.0e-3 * std::sqrt(patch.size), std::max(1, count / inlets), starts);
        } else if (patch.kind == FlowBoundary::Wall && inlets == 0) {
            // Around a body, the lines that pass close to it show the most.
            double size = std::sqrt(patch.size);
            spread(patch.triangles, -0.03 * size, count, starts);
        }
    }
    return starts;
}

} // namespace spark3d::simulation
