// Divides a scan into regions with one shape each.
#include "ransac.hpp"
#include "shapes.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <queue>
#include <tuple>
#include <utility>

namespace spark3d::scan {

namespace {

constexpr int kNone = -1;
constexpr std::size_t kMostSearched = 25000; // Points that the search for shapes looks at
constexpr double kLeastCosine = 0.93;         // Between the surface and the shape that explains it
constexpr double kReach = 0.6;                // How far a shape reaches, as a part of the allowed error
constexpr double kLittleBias = 0.05;          // As a part of the allowed error, see Judge
constexpr double kMostGrowth = 1.12;        // When its reach is twice as wide
constexpr double kMostGrowthOfPlane = 1.25; // Slow waves of a scan let a wide face grow in patches
constexpr double kMostErrorOfRing = 0.55;    // As a part of the allowed error, which is three times what chance explains
constexpr std::size_t kLeastOfFlat = 20;     // Points that show a flat face between edges
constexpr double kMostGrowthOfGood = 1.2;   // For a shape without any bias

double CosineTo(const FittedShape& shape, const Vec3& point, const Vec3& normal) {
    const Vec3 d = Minus(point, shape.origin);
    switch (shape.kind) {
    case RegionKind::Plane: return std::abs(Dot(normal, shape.axis));
    case RegionKind::Ball: return std::abs(Dot(normal, Unit(d)));
    case RegionKind::Cylinder: return std::abs(Dot(normal, Unit(Add(d, shape.axis, -Dot(d, shape.axis)))));
    case RegionKind::Cone: {
        const double along = Dot(d, shape.axis);
        const Vec3 away = Unit(Add(d, shape.axis, -along));
        const Vec3 way = Add(Times(away, std::cos(shape.halfAngle)), shape.axis, along < 0.0 ? std::sin(shape.halfAngle) : -std::sin(shape.halfAngle));
        return std::abs(Dot(normal, way));
    }
    case RegionKind::Ring: {
        const double along = Dot(d, shape.axis);
        const Vec3 away = Unit(Add(d, shape.axis, -along));
        return std::abs(Dot(normal, Unit(Add(d, away, -shape.radius))));
    }
    case RegionKind::Free: break;
    }
    return 1.0;
}

/// The simplest kind first.
constexpr std::array kKinds{RegionKind::Plane, RegionKind::Ball, RegionKind::Cylinder, RegionKind::Cone, RegionKind::Ring};

/// A ring with a huge tube explains many a sculpted surface. A real one shows a good part of its tube.
bool IsRingEnough(const FittedShape& shape, const std::vector<Sample>& samples) {
    if (shape.kind != RegionKind::Ring) {
        return true;
    }
    constexpr double kLeastTurn = 0.6; // Radians
    double cosines = 0.0, sines = 0.0;
    std::vector<double> turns;
    for (const auto& s : samples) {
        const Vec3 d = Minus(s.point, shape.origin);
        const double along = Dot(d, shape.axis);
        turns.push_back(std::atan2(along, Norm(Cross(d, shape.axis)) - shape.radius));
        cosines += std::cos(turns.back());
        sines += std::sin(turns.back());
    }
    const double middle = std::atan2(sines, cosines);
    const auto wide = std::count_if(turns.begin(), turns.end(), [middle](double turn) {
        return std::abs(std::remainder(turn - middle, 2.0 * std::numbers::pi)) > 0.35 * kLeastTurn;
    });
    return 10 * wide > static_cast<std::ptrdiff_t>(turns.size());
}

/// How far two shapes are apart at the points, whichever side counts as outside
double Apart(const FittedShape& one, const FittedShape& other, const std::vector<Sample>& samples) {
    double same = 0.0, turned = 0.0;
    for (const auto& s : samples) {
        const double a = one.Distance(s.point), b = other.Distance(s.point);
        same = std::max(same, std::abs(a - b));
        turned = std::max(turned, std::abs(a + b));
    }
    return std::min(same, turned);
}

/// Whether a kind with more freedom is worth it. Any of them follows the errors of the scan a little better than
/// a simpler one, so that a flat face would become a huge cylinder.
bool IsBetter(const FittedShape& shape, const std::optional<FittedShape>& simpler, const std::vector<Sample>& samples, double error) {
    if (!simpler) {
        return true;
    }
    if (simpler->kind == RegionKind::Ball && (shape.kind == RegionKind::Cylinder || shape.kind == RegionKind::Cone)) {
        return shape.error < 1.05 * simpler->error; // A narrow band around an axis fits a ball just as well, but is hardly ever one.
    }
    if (shape.error > 0.95 * simpler->error) {
        return false;
    }
    if (simpler->kind == RegionKind::Cylinder && shape.kind == RegionKind::Cone) {
        return Apart(*simpler, shape, samples) > 0.8 * error; // A short rounded edge also lies on a slim cone.
    }
    if (simpler->kind != RegionKind::Plane) {
        return true;
    }
    // Rounded edges beside a flat face pull it to a cone that is hardly one.
    constexpr double kNearlyFlat = 1.5; // Half of the angle, 86 degrees
    if (shape.kind == RegionKind::Cone && shape.halfAngle > kNearlyFlat) {
        return false;
    }
    return Apart(*simpler, shape, samples) > 0.8 * error;
}

} // namespace

double ScanMesh::ErrorFor(const FindOptions& options) const {
    return options.error > 0.0 ? options.error : std::max(3.0 * scatter_, (isExact_ ? 2.0e-4 : 2.0e-5) * size_);
}

namespace {

/// Whether points lie on a shape by more than chance. On the right one, the distances of neighbors have
/// nothing to do with each other and cancel out. On a wrong one, whole patches lie on the same side.
class Judge {
public:
    /// `patchOf` numbers the patches of the points, and has one entry for each sample.
    Judge(const std::vector<Sample>& samples, std::vector<int> patchOf, double error)
        : samples_(samples), patchOf_(std::move(patchOf)), error_(error) {
        patches_ = patchOf_.empty() ? 0 : *std::max_element(patchOf_.begin(), patchOf_.end()) + 1;
    }

    /// How far whole patches are from the shape.
    [[nodiscard]] double Bias(const FittedShape& shape) const {
        std::vector<double> sums(static_cast<std::size_t>(patches_), 0.0);
        std::vector<double> counts(sums.size(), 0.0);
        double squares = 0.0;
        for (std::size_t i = 0; i < samples_.size(); ++i) {
            const double d = shape.Distance(samples_[i].point);
            const auto patch = static_cast<std::size_t>(patchOf_[i]);
            sums[patch] += d;
            counts[patch] += 1.0;
            squares += d * d;
        }
        const double scatter = squares / static_cast<double>(samples_.size());
        double all = 0.0, weights = 0.0;
        for (std::size_t p = 0; p < sums.size(); ++p) {
            if (counts[p] >= 8.0) {
                const double mean = sums[p] / counts[p];
                all += counts[p] * (mean * mean - scatter / counts[p]);
                weights += counts[p];
            }
        }
        return weights > 0.0 ? std::sqrt(std::max(0.0, all / weights)) : std::sqrt(scatter);
    }

    [[nodiscard]] bool Accepts(const FittedShape& shape) const { return shape.error < error_ && Bias(shape) < kMostBias * error_; }

private:
    static constexpr double kMostBias = 0.45;
    const std::vector<Sample>& samples_;
    std::vector<int> patchOf_;
    double error_;
    int patches_ = 0;
};

} // namespace

std::vector<int> ScanMesh::FindIn(const std::vector<char>& inside, const FindOptions& options, double error,
                                  std::vector<FittedShape>& shapes, const Progress& progress) const {
    const double smallest = options.smallest;
    std::vector<int> label(points_.size(), kNone);
    std::vector<int> mark(points_.size(), 0);
    int marks = 0;
    std::vector<int> patch(points_.size(), kNone);

    // Numbers patches of neighbors among the marked points.
    const auto patchesOf = [&](const std::vector<std::uint32_t>& group) {
        constexpr std::size_t kPatch = 60;
        const int mine = ++marks;
        for (const auto i : group) {
            mark[i] = mine;
        }
        int patches = 0;
        for (const auto i : group) {
            patch[i] = kNone;
        }
        std::vector<std::uint32_t> front;
        for (const auto start : group) {
            if (patch[start] != kNone) {
                continue;
            }
            front.assign(1, start);
            patch[start] = patches;
            for (std::size_t at = 0; at < front.size() && front.size() < kPatch; ++at) {
                for (std::size_t k = firstNext_[front[at]]; k < firstNext_[front[at] + 1] && front.size() < kPatch; ++k) {
                    if (const auto n = next_[k]; mark[n] == mine && patch[n] == kNone) {
                        patch[n] = patches;
                        front.push_back(n);
                    }
                }
            }
            ++patches;
        }
        std::vector<int> out;
        out.reserve(group.size());
        for (const auto i : group) {
            out.push_back(patch[i]);
        }
        return out;
    };
    const auto samplesOf = [&](const std::vector<std::uint32_t>& group) {
        std::vector<Sample> samples;
        samples.reserve(group.size());
        for (const auto i : group) {
            samples.push_back({points_[i], around_[i].normal});
        }
        return samples;
    };
    /// The points of a group without those near its rim, which may lie on what comes next.
    const auto innerOf = [&](const std::vector<std::uint32_t>& group) {
        auto inner = group;
        for (int ring = 0; ring < 3; ++ring) {
            const int mine = ++marks;
            for (const auto i : inner) {
                mark[i] = mine;
            }
            std::vector<std::uint32_t> kept;
            for (const auto i : inner) {
                const auto isIn = [&](std::uint32_t n) { return mark[n] == mine; };
                const auto at = [&](std::size_t k) { return next_.begin() + static_cast<std::ptrdiff_t>(k); };
                if (std::all_of(at(firstNext_[i]), at(firstNext_[i + 1]), isIn)) {
                    kept.push_back(i);
                }
            }
            inner = std::move(kept);
        }
        return 3 * inner.size() > group.size() ? inner : group;
    };
    /// The shape that explains the points best.
    const auto explain = [&](const std::vector<std::uint32_t>& all, const FittedShape& found) -> std::optional<FittedShape> {
        const auto group = innerOf(all);
        const auto samples = samplesOf(group);
        const Judge judge(samples, patchesOf(group), error);
        std::optional<FittedShape> best;
        for (const auto kind : kKinds) {
            const auto start = kind == found.kind ? std::optional(found) : Guess(kind, samples);
            const auto fitted = start ? Refine(*start, samples, 6000) : std::nullopt;
            // A ring also comes close to a bevel together with the round face below it.
            const bool isLoose = fitted && kind == RegionKind::Ring && fitted->error > kMostErrorOfRing * error;
            if (fitted && !isLoose && judge.Accepts(*fitted) && IsRingEnough(*fitted, samples) && IsBetter(*fitted, best, samples, error)) {
                best = fitted;
            }
        }
        return best;
    };

    const auto bias = [&](const std::vector<std::uint32_t>& group, const FittedShape& shape) {
        const auto samples = samplesOf(group);
        return Judge(samples, patchesOf(group), error).Bias(shape);
    };

    /// Low walls that meet at edges also lie close to one cone. When flat faces explain such pieces better, this
    /// returns the pieces with their planes.
    const auto flatPieces = [&](const std::vector<std::uint32_t>& group, const FittedShape& shape) {
        std::vector<std::pair<std::vector<std::uint32_t>, FittedShape>> out;
        if (shape.kind == RegionKind::Plane) {
            return out;
        }
        const int mine = ++marks;
        for (const auto i : group) {
            mark[i] = mine;
        }
        double squares = 0.0, before = 0.0;
        for (const auto start : group) {
            if (mark[start] != mine) {
                continue;
            }
            std::vector<std::uint32_t> piece{start};
            mark[start] = 0;
            for (std::size_t at = 0; at < piece.size(); ++at) {
                for (std::size_t k = firstNext_[piece[at]]; k < firstNext_[piece[at] + 1]; ++k) {
                    if (const auto n = next_[k]; mark[n] == mine) {
                        mark[n] = 0;
                        piece.push_back(n);
                    }
                }
            }
            if (piece.size() < kLeastOfFlat) {
                continue; // Decides nothing
            }
            const auto flat = explain(piece, {});
            if (!flat || flat->kind != RegionKind::Plane) {
                return decltype(out){};
            }
            for (const auto i : piece) {
                squares += std::pow(flat->Distance(points_[i]), 2);
                before += std::pow(shape.Distance(points_[i]), 2);
            }
            out.emplace_back(std::move(piece), *flat);
        }
        return out.size() > 1 && std::sqrt(squares) < std::sqrt(before) ? out : decltype(out){};
    };

    const double pointArea = area_ / static_cast<double>(std::max<std::size_t>(points_.size(), 1));
    const auto least = std::max<std::size_t>(40, static_cast<std::size_t>(smallest / std::max(pointArea, 1.0e-300)));
    constexpr int kRounds = 4;
    for (int round = 0; round < kRounds; ++round) {
        std::vector<std::uint32_t> open;
        for (std::uint32_t i = 0; i < points_.size(); ++i) {
            if (inside[i] && label[i] == kNone && !around_[i].crease) {
                open.push_back(i);
            }
        }
        const std::size_t stride = (open.size() + kMostSearched - 1) / kMostSearched;
        if (stride == 0) {
            break;
        }
        std::vector<Sample> samples;
        std::vector<std::uint32_t> who;
        for (std::size_t k = 0; k < open.size(); k += stride) {
            samples.push_back({around_[open[k]].smooth, around_[open[k]].normal});
            who.push_back(open[k]);
        }
        SearchOptions search;
        search.distance = error * (round == 0 ? 1.0 : 0.5);
        search.gap = 3.0 * spacing_ * std::sqrt(static_cast<double>(stride));
        search.leastCosine = 0.95;
        search.least = std::max<std::size_t>(30, least / stride / 2);
        auto found = SearchShapes(samples, search, [&](double share) {
            return !progress || progress((round + 0.8 * share) / kRounds);
        });
        if (progress && !progress((round + 0.8) / kRounds)) {
            return {};
        }
        std::sort(found.begin(), found.end(), [](const FoundShape& a, const FoundShape& b) { return a.samples.size() > b.samples.size(); });
        bool isNew = false;
        for (const auto& each : found) {
            std::vector<std::uint32_t> group;
            for (const auto s : each.samples) {
                if (label[who[s]] == kNone) {
                    group.push_back(who[s]);
                }
            }
            if (group.size() < search.least) {
                continue;
            }
            // Goes on over the mesh as far as the shape fits.
            const auto grow = [&](const FittedShape& shape, double distance) {
                const int mine = ++marks;
                std::vector<std::uint32_t> grown;
                const auto take = [&](std::uint32_t i) {
                    if (inside[i] && label[i] == kNone && !around_[i].crease && mark[i] != mine &&
                        std::abs(shape.Distance(around_[i].smooth)) < distance &&
                        CosineTo(shape, around_[i].smooth, around_[i].normal) > kLeastCosine) {
                        mark[i] = mine;
                        grown.push_back(i);
                    }
                };
                std::for_each(group.begin(), group.end(), take);
                for (std::size_t at = 0; at < grown.size(); ++at) {
                    for (std::size_t k = firstNext_[grown[at]]; k < firstNext_[grown[at] + 1]; ++k) {
                        take(next_[k]);
                    }
                }
                return grown;
            };
            auto shape = explain(group, each.shape);
            for (int pass = 0; shape && pass < 2; ++pass) {
                group = grow(*shape, kReach * error);
                shape = group.size() < least ? std::nullopt : explain(group, *shape);
            }
            if (!shape) {
                continue;
            }
            if (auto pieces = flatPieces(group, *shape); !pieces.empty()) {
                for (auto& [piece, flat] : pieces) {
                    group = std::move(piece);
                    auto whole = grow(flat, kReach * error); // The cone may have covered only a part of it.
                    if (const auto again = explain(whole, flat); again && again->kind == RegionKind::Plane) {
                        flat = *again;
                        group = std::move(whole);
                    }
                    for (const auto i : group) {
                        label[i] = static_cast<int>(shapes.size());
                    }
                    shapes.push_back(flat);
                }
                isNew = true;
                continue;
            }
            // A piece of a sculpted surface also looks flat or round for a while. But there, a wider limit takes
            // in more and more of the surface, while a real face ends at its edges.
            auto wide = grow(*shape, 2.0 * kReach * error);
            const bool isBiased = bias(group, *shape) > kLittleBias * error;
            const double most = shape->kind == RegionKind::Plane ? kMostGrowthOfPlane : isBiased ? kMostGrowth : kMostGrowthOfGood;
            if (static_cast<double>(wide.size()) > most * static_cast<double>(group.size())) {
                continue;
            }
            if (isBiased) {
                group = std::move(wide); // The scan has slow waves here, which would leave islands.
            }
            for (const auto i : group) {
                label[i] = static_cast<int>(shapes.size());
            }
            shapes.push_back(*shape);
            isNew = true;
        }
        if (!isNew && round > 0) {
            break;
        }
    }

    // What is left in one piece between edges and exact shapes is a free region.
    std::vector<std::uint32_t> piece;
    for (std::uint32_t i = 0; i < points_.size(); ++i) {
        if (!inside[i] || label[i] != kNone || around_[i].crease) {
            continue;
        }
        const int mine = static_cast<int>(shapes.size());
        piece.assign(1, i);
        label[i] = mine;
        for (std::size_t at = 0; at < piece.size(); ++at) {
            for (std::size_t k = firstNext_[piece[at]]; k < firstNext_[piece[at] + 1]; ++k) {
                if (const auto n = next_[k]; inside[n] && label[n] == kNone && !around_[n].crease) {
                    label[n] = mine;
                    piece.push_back(n);
                }
            }
        }
        // The search now and then misses a small face that has edges all around.
        const auto shape = piece.size() < kLeastOfFlat ? std::nullopt : explain(piece, {});
        const bool isFlat = shape && shape->kind == RegionKind::Plane;
        shapes.push_back(shape && (isFlat || piece.size() >= least) ? *shape : FittedShape{});
        if (piece.size() < least && !isFlat) {
            for (const auto k : piece) {
                label[k] = -2; // Joins a neighbor
            }
            shapes.pop_back();
        }
    }
    for (auto& each : label) {
        each = std::max(each, kNone);
    }

    // From points to triangles. Those at edges go to the neighbor whose shape is the nearest.
    std::vector<int> of(corners_.size(), kNone);
    using Offer = std::tuple<double, std::size_t, int>; // How bad, triangle, region
    std::priority_queue<Offer, std::vector<Offer>, std::greater<>> offers;
    const auto badness = [&](std::size_t t, int region) {
        const auto& c = corners_[t];
        const auto& shape = shapes[static_cast<std::size_t>(region)];
        if (shape.kind == RegionKind::Free) {
            return 0.5 * error;
        }
        const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
        return std::abs(shape.Distance(middle));
    };
    const auto isInside = [&](std::size_t t) { return inside[corners_[t][0]] && inside[corners_[t][1]] && inside[corners_[t][2]]; };
    const auto offerFrom = [&](std::size_t t) {
        for (const int n : beside_[t]) {
            if (n >= 0 && of[static_cast<std::size_t>(n)] == kNone && isInside(static_cast<std::size_t>(n))) {
                offers.emplace(badness(static_cast<std::size_t>(n), of[t]), static_cast<std::size_t>(n), of[t]);
            }
        }
    };
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        if (label[c[0]] != kNone && label[c[0]] == label[c[1]] && label[c[1]] == label[c[2]]) {
            of[t] = label[c[0]];
        }
    }
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (of[t] != kNone) {
            offerFrom(t);
        }
    }
    while (!offers.empty()) {
        const auto [bad, t, region] = offers.top();
        offers.pop();
        if (of[t] == kNone) {
            of[t] = region;
            offerFrom(t);
        }
    }
    JoinCrumbs(of, shapes, error);
    return of;
}

void ScanMesh::JoinCrumbs(std::vector<int>& of, const std::vector<FittedShape>& shapes, double error) const {
    struct Piece {
        double area = 0.0;
        std::vector<std::size_t> triangles;
        struct Neighbor {
            int region = kNone;
            int smooth = 0; // Shared sides without an edge of the surface there
        };
        std::vector<Neighbor> beside;
        int sides = 0; // Shared with any region
    };
    std::vector<Piece> pieces(shapes.size());
    for (std::size_t t = 0; t < of.size(); ++t) {
        if (of[t] == kNone) {
            continue;
        }
        auto& piece = pieces[static_cast<std::size_t>(of[t])];
        piece.area += areas_[t];
        piece.triangles.push_back(t);
        for (const int n : beside_[t]) {
            const int other = n < 0 ? kNone : of[static_cast<std::size_t>(n)];
            if (other == kNone || other == of[t]) {
                continue;
            }
            auto known = std::find_if(piece.beside.begin(), piece.beside.end(), [other](const auto& each) { return each.region == other; });
            if (known == piece.beside.end()) {
                known = piece.beside.insert(known, {other, 0});
            }
            ++piece.sides;
            const auto& c = corners_[t];
            known->smooth += std::none_of(c.begin(), c.end(), [this](std::uint32_t i) { return around_[i].crease; }) ? 1 : 0;
        }
    }
    std::vector<std::size_t> order(pieces.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return pieces[a].area < pieces[b].area; });
    std::vector<int> to(pieces.size());
    std::iota(to.begin(), to.end(), 0);
    for (const auto little : order) {
        const auto& piece = pieces[little];
        double best = 0.6 * error;
        for (const auto& [other, smooth] : piece.beside) {
            const auto& shape = shapes[static_cast<std::size_t>(other)];
            const double share = piece.area / pieces[static_cast<std::size_t>(other)].area;
            if (shape.kind == RegionKind::Free) {
                // A spot of a sculpted surface that happens to look flat or round
                const auto kind = shapes[little].kind;
                const double most = kind == RegionKind::Plane || kind == RegionKind::Free ? 0.1 : 0.5;
                if (share < most && 10 * smooth > 6 * piece.sides) {
                    to[little] = other;
                    break;
                }
                continue;
            }
            if (share > 0.2) {
                continue;
            }
            double squares = 0.0;
            for (const auto t : piece.triangles) {
                const auto& c = corners_[t];
                const double d = shape.Distance(Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0));
                squares += d * d;
            }
            if (const double away = std::sqrt(squares / static_cast<double>(piece.triangles.size())); away < best) {
                best = away;
                to[little] = other;
            }
        }
    }
    for (auto& each : of) {
        while (each != kNone && to[static_cast<std::size_t>(each)] != each) {
            each = to[static_cast<std::size_t>(each)];
        }
    }
}

void ScanMesh::JoinFlat(kernel::MeshFaces& faces, double error) const {
    constexpr double kSameWay = 0.9995; // 1.8 degrees
    std::vector<std::vector<std::size_t>> triangles(faces.kinds.size());
    std::vector<double> areas(faces.kinds.size(), 0.0);
    std::vector<Vec3> normals(faces.kinds.size());
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (faces.of[t] >= 0) {
            const auto face = static_cast<std::size_t>(faces.of[t]);
            triangles[face].push_back(t);
            areas[face] += areas_[t];
            normals[face] = Add(normals[face], NormalOf(t), areas_[t]);
        }
    }
    std::vector<std::size_t> order(faces.kinds.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&areas](std::size_t a, std::size_t b) { return areas[a] > areas[b]; });
    std::vector<char> done(faces.kinds.size(), 0);
    std::vector<std::size_t> group;
    for (const auto seed : order) {
        if (done[seed] != 0 || faces.kinds[seed] != kernel::MeshFaces::Kind::Plane || triangles[seed].empty()) {
            continue;
        }
        done[seed] = 1;
        const Vec3 normal = Unit(normals[seed]);
        const Vec3 origin = points_[corners_[triangles[seed].front()][0]];
        const auto fits = [&](std::size_t face) {
            return Dot(Unit(normals[face]), normal) > kSameWay && std::all_of(triangles[face].begin(), triangles[face].end(), [&](std::size_t t) {
                       return std::all_of(corners_[t].begin(), corners_[t].end(),
                                          [&](std::uint32_t i) { return std::abs(Dot(Minus(points_[i], origin), normal)) < error; });
                   });
        };
        group.assign(1, seed);
        for (std::size_t at = 0; at < group.size(); ++at) {
            for (const auto t : triangles[group[at]]) {
                for (const int n : beside_[t]) {
                    const int other = n < 0 ? kNone : faces.of[static_cast<std::size_t>(n)];
                    if (other != kNone && done[static_cast<std::size_t>(other)] == 0 && fits(static_cast<std::size_t>(other))) {
                        done[static_cast<std::size_t>(other)] = 1;
                        group.push_back(static_cast<std::size_t>(other));
                    }
                }
            }
        }
        for (const auto face : group) {
            for (const auto t : triangles[face]) {
                faces.of[t] = static_cast<int>(seed);
            }
        }
    }
}

std::vector<int> ScanMesh::FindExact(const FindOptions& options, std::vector<FittedShape>& shapes, const Progress& progress) const {
    auto faces = kernel::FindMeshFaces({points_, corners_});
    JoinFlat(faces, ErrorFor(options));
    if (progress && !progress(0.4)) {
        return {};
    }
    using Kind = kernel::MeshFaces::Kind;
    const auto isFlat = [&](int face) { return faces.kinds[static_cast<std::size_t>(face)] == Kind::Plane; };
    std::vector<double> areas(faces.kinds.size(), 0.0);
    std::vector<std::vector<int>> smooth(faces.kinds.size()); // The flat faces that go on without an edge
    std::vector<Vec3> normals(faces.kinds.size());
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (faces.of[t] >= 0) {
            const auto face = static_cast<std::size_t>(faces.of[t]);
            areas[face] += areas_[t];
            normals[face] = Add(normals[face], NormalOf(t), areas_[t]);
        }
    }
    for (auto& normal : normals) {
        normal = Unit(normal);
    }
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const int face = faces.of[t];
        for (const int n : beside_[t]) {
            const int other = n < 0 ? kNone : faces.of[static_cast<std::size_t>(n)];
            if (face >= 0 && other >= 0 && other != face && isFlat(face) && isFlat(other) &&
                Dot(normals[static_cast<std::size_t>(face)], normals[static_cast<std::size_t>(other)]) > kSharpCosine) {
                smooth[static_cast<std::size_t>(face)].push_back(other);
            }
        }
    }
    // The facets of a sculpted surface go on into others of about the same size. A face that was drawn flat
    // has edges around it, or only a few flat neighbors, or is much larger than they are.
    constexpr std::size_t kFew = 4;
    constexpr double kMuchLarger = 8.0;
    constexpr double kLeastFace = 0.15; // Even a small hole counts, but not a single splinter
    std::vector<int> now(faces.kinds.size(), kNone);
    std::vector<char> known(faces.kinds.size(), 0);
    std::vector<int> group;
    for (std::size_t f = 0; f < faces.kinds.size(); ++f) {
        auto& beside = smooth[f];
        std::sort(beside.begin(), beside.end());
        beside.erase(std::unique(beside.begin(), beside.end()), beside.end());
    }
    for (std::size_t f = 0; f < faces.kinds.size(); ++f) {
        if (known[f] != 0) {
            continue;
        }
        group.assign(1, static_cast<int>(f));
        known[f] = 1;
        for (std::size_t at = 0; at < group.size(); ++at) {
            for (const int n : smooth[static_cast<std::size_t>(group[at])]) {
                if (known[static_cast<std::size_t>(n)] == 0) {
                    known[static_cast<std::size_t>(n)] = 1;
                    group.push_back(n);
                }
            }
        }
        for (const int member : group) {
            const auto m = static_cast<std::size_t>(member);
            double around = 0.0;
            for (const int n : smooth[m]) {
                around += areas[static_cast<std::size_t>(n)] / static_cast<double>(smooth[m].size());
            }
            if (areas[m] > kLeastFace * options.smallest && (group.size() <= kFew || (areas[m] > options.smallest && areas[m] > kMuchLarger * around))) {
                now[m] = static_cast<int>(shapes.size());
                FittedShape shape;
                switch (faces.kinds[m]) {
                case Kind::Plane: shape.kind = RegionKind::Plane; break;
                case Kind::Cylinder: shape.kind = RegionKind::Cylinder; break;
                case Kind::Cone: shape.kind = RegionKind::Cone; break;
                case Kind::Ball: shape.kind = RegionKind::Ball; break;
                case Kind::Ring: shape.kind = RegionKind::Ring; break;
                }
                shapes.push_back(shape);
            }
        }
    }
    std::vector<int> of(corners_.size(), kNone);
    std::vector<char> left(points_.size(), 0);
    std::size_t open = 0;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        of[t] = faces.of[t] < 0 ? kNone : now[static_cast<std::size_t>(faces.of[t])];
        if (of[t] == kNone) {
            for (const auto i : corners_[t]) {
                open += left[i] == 0 ? 1 : 0;
                left[i] = 1;
            }
        }
    }

    // Other programs lay an even grid over round faces, which the search for scans finds better.
    constexpr std::size_t kEnoughToSearch = 200;
    if (open > kEnoughToSearch) {
        std::vector<FittedShape> more;
        const auto found = FindIn(left, options, ErrorFor(options), more, [&](double share) { return !progress || progress(0.4 + 0.6 * share); });
        if (found.empty()) {
            return {};
        }
        const int first = static_cast<int>(shapes.size());
        for (std::size_t t = 0; t < of.size(); ++t) {
            if (of[t] == kNone && found[t] != kNone && more[static_cast<std::size_t>(found[t])].kind != RegionKind::Free) {
                of[t] = first + found[t];
            }
        }
        shapes.insert(shapes.end(), more.begin(), more.end());
    }

    // What nothing explains stays together up to the next edge. Crumbs go to the neighbor with the longest side.
    std::vector<std::size_t> piece;
    std::vector<std::vector<std::size_t>> crumbs;
    for (std::size_t start = 0; start < of.size(); ++start) {
        if (of[start] != kNone) {
            continue;
        }
        const int mine = static_cast<int>(shapes.size());
        shapes.push_back({});
        piece.assign(1, start);
        of[start] = mine;
        for (std::size_t at = 0; at < piece.size(); ++at) {
            const Vec3 normal = NormalOf(piece[at]);
            for (const int n : beside_[piece[at]]) {
                if (n >= 0 && of[static_cast<std::size_t>(n)] == kNone && Dot(normal, NormalOf(static_cast<std::size_t>(n))) > kSharpCosine) {
                    of[static_cast<std::size_t>(n)] = mine;
                    piece.push_back(static_cast<std::size_t>(n));
                }
            }
        }
        double area = 0.0;
        for (const auto t : piece) {
            area += areas_[t];
        }
        if (area < options.smallest) {
            crumbs.push_back(piece);
        }
    }
    std::vector<char> isCrumb(shapes.size(), 0);
    for (const auto& crumb : crumbs) {
        isCrumb[static_cast<std::size_t>(of[crumb.front()])] = 1;
    }
    for (bool goesOn = true; goesOn;) { // Crumbs beside crumbs wait until those have a place.
        goesOn = false;
        for (const auto& crumb : crumbs) {
            const int mine = of[crumb.front()];
            if (isCrumb[static_cast<std::size_t>(mine)] == 0) {
                continue;
            }
            std::map<int, double> sides;
            for (const auto t : crumb) {
                for (std::size_t side = 0; side < 3; ++side) {
                    const int other = beside_[t][side] < 0 ? kNone : of[static_cast<std::size_t>(beside_[t][side])];
                    if (other != kNone && isCrumb[static_cast<std::size_t>(other)] == 0) {
                        sides[other] += Norm(Minus(points_[corners_[t][side]], points_[corners_[t][(side + 1) % 3]]));
                    }
                }
            }
            const auto longest = std::max_element(sides.begin(), sides.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            if (longest != sides.end()) {
                for (const auto t : crumb) {
                    of[t] = longest->first;
                }
                goesOn = true;
            }
        }
    }
    return of;
}

Result<Regions> ScanMesh::Find(const FindOptions& options, const Progress& progress) const {
    using Out = Result<Regions>;
    if (!CanFindRegions()) {
        return Out::Failure("This build cannot find regions in a scan");
    }
    if ((points_.size() < 100 && !isExact_) || !(size_ > 0.0)) {
        return Out::Failure("This mesh has too few points to be a scan");
    }
    FindOptions all = options;
    if (!(all.smallest > 0.0)) {
        all.smallest = 0.0005 * area_;
    }
    std::vector<FittedShape> shapes;
    auto of = isExact_ ? FindExact(all, shapes, progress)
                       : FindIn(std::vector<char>(points_.size(), 1), all, ErrorFor(options), shapes, progress);
    if (of.empty()) {
        return Out::Failure("Stopped");
    }
    std::vector<std::optional<RegionKind>> kinds;
    for (const auto& shape : shapes) {
        kinds.emplace_back(shape.kind);
    }
    // Pieces that no region reaches, such as crumbs beside the part, stay together.
    for (auto& each : of) {
        each = each == kNone ? static_cast<int>(kinds.size()) : each;
    }
    kinds.emplace_back(RegionKind::Free);
    auto found = Fit(std::move(of), kinds);
    for (auto& region : found.regions) {
        // Triangles at the edges can spoil a small region so much that its shape says nothing.
        if (region.shape.error > 2.0 * ErrorFor(options)) {
            region.shape = {};
            region.hollow = false;
        }
    }
    return Out::Success(std::move(found));
}

Region ScanMesh::FitOne(const std::vector<Sample>& points, std::optional<RegionKind> kind) const {
    Region region;
    if (points.size() < (isExact_ ? 3 : 20)) {
        return region;
    }
    const double error = ErrorFor({});
    std::optional<FittedShape> best;
    for (const auto each : kKinds) {
        if (kind.value_or(each) != each) {
            continue;
        }
        std::optional<FittedShape> start = Guess(each, points);
        if (each == RegionKind::Ring) {
            SearchOptions search;
            search.distance = 2.0 * error;
            search.gap = 10.0 * spacing_;
            search.leastCosine = 0.9;
            search.least = points.size() / 3;
            search.onlyRings = true;
            const std::size_t stride = points.size() / 5000 + 1; // Enough to find where a single ring is
            std::vector<Sample> some;
            for (std::size_t i = 0; i < points.size(); i += stride) {
                some.push_back(points[i]);
            }
            search.least /= stride;
            const auto found = best && best->error < 0.5 * error ? std::vector<FoundShape>{} : SearchShapes(some, search, {});
            start = found.empty() ? std::nullopt : std::optional(found.front().shape);
        }
        auto fitted = start ? Refine(*start, points) : std::nullopt;
        if (!fitted && start && isExact_ && each == RegionKind::Plane) {
            fitted = start; // A single triangle is too little to refine, but its plane is exact.
        }
        if (fitted && isExact_ && kind) {
            // Crumbs that joined the face at its edges would pull it aside.
            for (const double reach : {4.0 * error, error}) {
                std::vector<Sample> close;
                std::copy_if(points.begin(), points.end(), std::back_inserter(close),
                             [&](const Sample& s) { return std::abs(fitted->Distance(s.point)) < reach; });
                if (close.size() == points.size() || 2 * close.size() < points.size() || close.size() < 3) {
                    break;
                }
                if (const auto better = Refine(*fitted, close)) {
                    fitted = better;
                }
            }
        }
        if (fitted && (kind || (fitted->error < 0.5 * error && IsRingEnough(*fitted, points))) && (kind || IsBetter(*fitted, best, points, error))) {
            best = fitted;
        }
    }
    if (best && best->kind != RegionKind::Plane) {
        // A flat face with small errors, or one that bends a little, also lies on some huge ball.
        constexpr double kHuge = 20.0;
        constexpr double kFlatEnough = 5.0e-4; // Of its width
        Vec3 low = points.front().point, high = low;
        for (const auto& [p, normal] : points) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        const double width = Norm(Minus(high, low));
        std::vector<Sample> close; // Without crumbs that joined the face at its edges
        std::copy_if(points.begin(), points.end(), std::back_inserter(close), [&](const Sample& s) { return std::abs(best->Distance(s.point)) < error; });
        const auto start = close.size() < 3 ? std::nullopt : Guess(RegionKind::Plane, close);
        if (const auto flat = start ? Refine(*start, close) : std::nullopt) {
            const bool isHuge = isExact_ && std::max(best->radius, best->tubeRadius) > kHuge * width;
            if ((isHuge && flat->error < error) || Apart(*flat, *best, close) < kFlatEnough * width) {
                best = flat;
            }
        }
    }
    region.shape = best.value_or(FittedShape{});
    if (best && best->kind != RegionKind::Plane) {
        const double step = std::max(1.0e-6 * size_, 1.0e-9);
        double outwards = 0.0;
        for (const auto& [point, normal] : points) {
            outwards += best->Distance(Add(point, normal, step)) > best->Distance(point) ? 1.0 : -1.0;
        }
        region.hollow = outwards < 0.0;
    }
    return region;
}

Regions ScanMesh::Fit(std::vector<int> of, const std::vector<std::optional<RegionKind>>& kinds) const {
    of.resize(corners_.size(), 0);
    int most = -1;
    for (auto& each : of) {
        each = std::max(0, each);
        most = std::max(most, each);
    }
    std::vector<int> all(static_cast<std::size_t>(most + 1));
    std::iota(all.begin(), all.end(), 0);
    return FitSome({}, std::move(of), all, kinds);
}

std::vector<std::vector<Sample>> ScanMesh::SamplesOf(const std::vector<int>& of, const std::vector<char>& wanted) const {
    std::vector<std::vector<Sample>> samples(wanted.size());
    if (isExact_) {
        // Every corner is on the face, also at its edges, and there is often no other.
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            if (wanted[static_cast<std::size_t>(of[t])] && areas_[t] > 0.0) {
                const Vec3 normal = NormalOf(t);
                for (const auto i : corners_[t]) {
                    samples[static_cast<std::size_t>(of[t])].push_back({points_[i], normal});
                }
            }
        }
        return samples;
    }
    // A point whose triangles belong to several regions says little about each of them.
    constexpr int kOpen = -2;
    std::vector<int> owner(points_.size(), kOpen);
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        for (const auto i : corners_[t]) {
            owner[i] = owner[i] == kOpen || owner[i] == of[t] ? of[t] : kNone;
        }
    }
    std::vector<std::vector<Sample>> rough(wanted.size());
    for (std::size_t i = 0; i < points_.size(); ++i) {
        if (owner[i] >= 0 && wanted[static_cast<std::size_t>(owner[i])]) {
            auto& list = around_[i].crease ? rough : samples;
            list[static_cast<std::size_t>(owner[i])].push_back({points_[i], around_[i].normal});
        }
    }
    for (std::size_t r = 0; r < samples.size(); ++r) {
        if (samples[r].size() < 20) {
            samples[r] = std::move(rough[r]);
        }
    }
    return samples;
}

Regions ScanMesh::FitSome(const Regions& before, std::vector<int> of, const std::vector<int>& changed,
                          const std::vector<std::optional<RegionKind>>& kinds) const {
    std::size_t count = before.regions.size();
    for (const int each : changed) {
        count = std::max(count, static_cast<std::size_t>(each) + 1);
    }
    std::vector<char> isChanged(count, 0);
    for (const int each : changed) {
        isChanged[static_cast<std::size_t>(each)] = 1;
    }
    std::vector<double> areas(count, 0.0);
    std::vector<char> isThere(count, 0);
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        areas[static_cast<std::size_t>(of[t])] += areas_[t];
        isThere[static_cast<std::size_t>(of[t])] = 1;
    }
    const auto samples = SamplesOf(of, isChanged);
    Regions out;
    out.noise = scatter_;
    std::vector<int> now(count, kNone);
    for (std::size_t r = 0; r < count; ++r) {
        if (!isThere[r]) {
            continue;
        }
        now[r] = static_cast<int>(out.regions.size());
        Region region;
        if (!isChanged[r]) {
            region = before.regions[r];
        } else if (const auto kind = r < kinds.size() ? kinds[r] : std::nullopt; kind != RegionKind::Free) {
            region = FitOne(samples[r], kind);
        }
        region.area = areas[r];
        out.regions.push_back(region);
    }
    for (auto& each : of) {
        each = now[static_cast<std::size_t>(each)];
    }
    out.of = std::move(of);
    return out;
}

Regions ScanMesh::Join(const Regions& regions, const std::vector<int>& which) const {
    if (which.size() < 2) {
        return regions;
    }
    const int to = *std::min_element(which.begin(), which.end());
    auto of = regions.of;
    for (auto& each : of) {
        each = std::find(which.begin(), which.end(), each) != which.end() ? to : each;
    }
    return FitSome(regions, std::move(of), {to}, {});
}

Regions ScanMesh::Treat(const Regions& regions, int which, std::optional<RegionKind> as) const {
    std::vector<std::optional<RegionKind>> kinds(regions.regions.size());
    kinds.at(static_cast<std::size_t>(which)) = as;
    return FitSome(regions, regions.of, {which}, kinds);
}

Result<Regions> ScanMesh::Split(const Regions& regions, int which, const Progress& progress) const {
    using Out = Result<Regions>;
    if (!CanFindRegions()) {
        return Out::Failure("This build cannot find regions in a scan");
    }
    std::vector<char> inside(points_.size(), 0);
    double area = 0.0;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (regions.of[t] == which) {
            area += areas_[t];
            for (const auto i : corners_[t]) {
                inside[i] = 1;
            }
        }
    }
    FindOptions options;
    options.smallest = 0.02 * area;
    std::vector<FittedShape> shapes;
    const auto found = FindIn(inside, options, 0.6 * ErrorFor({}), shapes, progress);
    if (found.empty()) {
        return Out::Failure("Stopped");
    }
    auto of = regions.of;
    std::vector<std::optional<RegionKind>> kinds(regions.regions.size());
    const int first = static_cast<int>(kinds.size());
    std::vector<int> changed;
    for (std::size_t t = 0; t < of.size(); ++t) {
        if (of[t] == which && found[t] >= 0) {
            of[t] = first + found[t];
        }
    }
    for (const auto& shape : shapes) {
        changed.push_back(static_cast<int>(kinds.size()));
        kinds.emplace_back(shape.kind);
    }
    if (std::find(of.begin(), of.end(), which) != of.end()) {
        changed.push_back(which);
        kinds[static_cast<std::size_t>(which)] = regions.regions[static_cast<std::size_t>(which)].shape.kind;
    }
    if (changed.empty()) {
        return Out::Success(regions);
    }
    auto out = FitSome(regions, std::move(of), changed, kinds);
    return Out::Success(out.regions.size() > regions.regions.size() ? std::move(out) : regions);
}

int ScanMesh::TriangleAt(const Vec3& place) const {
    int best = kNone;
    double nearest = std::numeric_limits<double>::max();
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
        const Vec3 d = Minus(middle, place);
        if (const double square = Dot(d, d); square < nearest) {
            nearest = square;
            best = static_cast<int>(t);
        }
    }
    return best;
}

Regions ScanMesh::Paint(const Regions& regions, const Vec3& place, double radius, int to) const {
    const int start = TriangleAt(place);
    if (start < 0) {
        return regions;
    }
    auto of = regions.of;
    to = to < 0 ? static_cast<int>(regions.regions.size()) : to;
    std::vector<int> changed{to};
    std::vector<char> seen(corners_.size(), 0);
    std::vector<int> front{start};
    seen[static_cast<std::size_t>(start)] = 1;
    for (std::size_t at = 0; at < front.size(); ++at) {
        const auto t = static_cast<std::size_t>(front[at]);
        if (std::find(changed.begin(), changed.end(), of[t]) == changed.end()) {
            changed.push_back(of[t]);
        }
        of[t] = to;
        for (const int n : beside_[t]) {
            if (n < 0 || seen[static_cast<std::size_t>(n)]) {
                continue;
            }
            const auto& c = corners_[static_cast<std::size_t>(n)];
            const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
            if (Norm(Minus(middle, place)) <= radius) {
                seen[static_cast<std::size_t>(n)] = 1;
                front.push_back(n);
            }
        }
    }
    // The regions that lost triangles keep their kind.
    std::vector<std::optional<RegionKind>> kinds;
    for (const auto& region : regions.regions) {
        kinds.emplace_back(region.shape.kind);
    }
    kinds.resize(std::max(kinds.size(), static_cast<std::size_t>(to) + 1));
    kinds[static_cast<std::size_t>(to)] = std::nullopt;
    return FitSome(regions, std::move(of), changed, kinds);
}

} // namespace spark3d::scan
