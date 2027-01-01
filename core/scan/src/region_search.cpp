#include "region_fits.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <queue>
#include <tuple>
#include <utility>
#include <vector>

// Finds the regions of a scan: first roughly, then with exact surfaces.
namespace spark3d::scan {

namespace {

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

/// Finds the shapes in a part of a scan
class RegionSearch {
public:
    RegionSearch(const ScanMesh& workspace, const std::vector<char>& inside, const FindOptions& options, double error,
                 std::vector<FittedShape>& shapes, const Progress& progress)
        : workspace_(workspace), inside_(inside), options_(options), error_(error), shapes_(shapes), progress_(progress) {}

    std::vector<int> Run();

private:
    using Offer = std::tuple<double, std::size_t, int>; // How bad, triangle, region

    /// Numbers patches of neighbors among the marked points.
    std::vector<int> PatchesOf(const std::vector<std::uint32_t>& group);
    std::vector<Sample> SamplesOf(const std::vector<std::uint32_t>& group);
    /// The points of a group without those near its rim, which may lie on what comes next.
    std::vector<std::uint32_t> InnerOf(const std::vector<std::uint32_t>& group);
    /// The shape that explains the points best.
    std::optional<FittedShape> Explain(const std::vector<std::uint32_t>& all, const FittedShape& found);
    double Bias(const std::vector<std::uint32_t>& group, const FittedShape& shape);
    /// Low walls that meet at edges also lie close to one cone. When flat faces explain such pieces better, this returns the pieces with their planes.
    std::vector<std::pair<std::vector<std::uint32_t>, FittedShape>> FlatPieces(const std::vector<std::uint32_t>& group, const FittedShape& shape);
    void TakeShape(const FoundShape& each, const std::vector<std::uint32_t>& who, const SearchOptions& search, bool& isNew);
    /// Goes on over the mesh as far as the shape fits.
    std::vector<std::uint32_t> Grow(const FittedShape& shape, double distance, std::vector<std::uint32_t>& group);
    void TakeLeftovers();
    std::vector<int> AssignTriangles();

    const ScanMesh& workspace_;
    const std::vector<char>& inside_;
    const FindOptions& options_;
    double error_;
    std::vector<FittedShape>& shapes_;
    const Progress& progress_;
    std::vector<int> label_;
    std::vector<int> mark_;
    int marks_ = 0;
    std::vector<int> patch_;
    unsigned long least_ = 0;
    std::vector<std::uint32_t> piece_;
};

std::vector<int> RegionSearch::Run() {
    const double smallest = options_.smallest;
    label_ = std::vector<int>(workspace_.points_.size(), kNone);
    mark_ = std::vector<int>(workspace_.points_.size(), 0);
    patch_ = std::vector<int>(workspace_.points_.size(), kNone);

    const double pointArea = workspace_.area_ / static_cast<double>(std::max<std::size_t>(workspace_.points_.size(), 1));
    least_ = std::max<std::size_t>(40, static_cast<std::size_t>(smallest / std::max(pointArea, 1.0e-300)));
    constexpr int kRounds = 4;
    for (int round = 0; round < kRounds; ++round) {
        std::vector<std::uint32_t> open;
        for (std::uint32_t i = 0; i < workspace_.points_.size(); ++i) {
            if (inside_[i] && label_[i] == kNone && !workspace_.around_[i].crease) {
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
            samples.push_back({workspace_.around_[open[k]].smooth, workspace_.around_[open[k]].normal});
            who.push_back(open[k]);
        }
        SearchOptions search;
        search.distance = error_ * (round == 0 ? 1.0 : 0.5);
        search.gap = 3.0 * workspace_.spacing_ * std::sqrt(static_cast<double>(stride));
        search.leastCosine = 0.95;
        search.least = std::max<std::size_t>(30, least_ / stride / 2);
        auto found = SearchShapes(samples, search, [&](double share) {
            return !progress_ || progress_((round + 0.8 * share) / kRounds);
        });
        if (progress_ && !progress_((round + 0.8) / kRounds)) {
            return {};
        }
        std::sort(found.begin(), found.end(), [](const FoundShape& a, const FoundShape& b) { return a.samples.size() > b.samples.size(); });
        bool isNew = false;
        for (const auto& each : found) {
            TakeShape(each, who, search, isNew);
        }
        if (!isNew && round > 0) {
            break;
        }
    }

    // What is left in one piece between edges and exact shapes is a free region.
    TakeLeftovers();
    for (auto& each : label_) {
        each = std::max(each, kNone);
    }

    return AssignTriangles();
}

std::vector<int> RegionSearch::PatchesOf(const std::vector<std::uint32_t>& group) {
    constexpr std::size_t kPatch = 60;
    const int mine = ++marks_;
    for (const auto i : group) {
        mark_[i] = mine;
    }
    int patches = 0;
    for (const auto i : group) {
        patch_[i] = kNone;
    }
    std::vector<std::uint32_t> front;
    for (const auto start : group) {
        if (patch_[start] != kNone) {
            continue;
        }
        front.assign(1, start);
        patch_[start] = patches;
        for (std::size_t at = 0; at < front.size() && front.size() < kPatch; ++at) {
            for (std::size_t k = workspace_.firstNext_[front[at]]; k < workspace_.firstNext_[front[at] + 1] && front.size() < kPatch; ++k) {
                if (const auto n = workspace_.next_[k]; mark_[n] == mine && patch_[n] == kNone) {
                    patch_[n] = patches;
                    front.push_back(n);
                }
            }
        }
        ++patches;
    }
    std::vector<int> out;
    out.reserve(group.size());
    for (const auto i : group) {
        out.push_back(patch_[i]);
    }
    return out;
}

std::vector<Sample> RegionSearch::SamplesOf(const std::vector<std::uint32_t>& group) {
    std::vector<Sample> samples;
    samples.reserve(group.size());
    for (const auto i : group) {
        samples.push_back({workspace_.points_[i], workspace_.around_[i].normal});
    }
    return samples;
}

std::vector<std::uint32_t> RegionSearch::InnerOf(const std::vector<std::uint32_t>& group) {
    auto inner = group;
    for (int ring = 0; ring < 3; ++ring) {
        const int mine = ++marks_;
        for (const auto i : inner) {
            mark_[i] = mine;
        }
        std::vector<std::uint32_t> kept;
        for (const auto i : inner) {
            const auto isIn = [&](std::uint32_t n) { return mark_[n] == mine; };
            const auto at = [&](std::size_t k) { return workspace_.next_.begin() + static_cast<std::ptrdiff_t>(k); };
            if (std::all_of(at(workspace_.firstNext_[i]), at(workspace_.firstNext_[i + 1]), isIn)) {
                kept.push_back(i);
            }
        }
        inner = std::move(kept);
    }
    return 3 * inner.size() > group.size() ? inner : group;
}

std::optional<FittedShape> RegionSearch::Explain(const std::vector<std::uint32_t>& all, const FittedShape& found) {
    const auto group = InnerOf(all);
    const auto samples = SamplesOf(group);
    const Judge judge(samples, PatchesOf(group), error_);
    std::optional<FittedShape> best;
    for (const auto kind : kKinds) {
        const auto start = kind == found.kind ? std::optional(found) : Guess(kind, samples);
        const auto fitted = start ? Refine(*start, samples, 6000) : std::nullopt;
        // A ring also comes close to a bevel together with the round face below it.
        const bool isLoose = fitted && kind == RegionKind::Ring && fitted->error > kMostErrorOfRing * error_;
        if (fitted && !isLoose && judge.Accepts(*fitted) && IsRingEnough(*fitted, samples) && IsBetter(*fitted, best, samples, error_)) {
            best = fitted;
        }
    }
    return best;
}

double RegionSearch::Bias(const std::vector<std::uint32_t>& group, const FittedShape& shape) {
    const auto samples = SamplesOf(group);
    return Judge(samples, PatchesOf(group), error_).Bias(shape);
}

std::vector<std::pair<std::vector<std::uint32_t>, FittedShape>> RegionSearch::FlatPieces(const std::vector<std::uint32_t>& group,
                                                                                         const FittedShape& shape) {
    std::vector<std::pair<std::vector<std::uint32_t>, FittedShape>> out;
    if (shape.kind == RegionKind::Plane) {
        return out;
    }
    const int mine = ++marks_;
    for (const auto i : group) {
        mark_[i] = mine;
    }
    double squares = 0.0;
    double before = 0.0;
    for (const auto start : group) {
        if (mark_[start] != mine) {
            continue;
        }
        std::vector<std::uint32_t> piece{start};
        mark_[start] = 0;
        for (std::size_t at = 0; at < piece.size(); ++at) {
            for (std::size_t k = workspace_.firstNext_[piece[at]]; k < workspace_.firstNext_[piece[at] + 1]; ++k) {
                if (const auto n = workspace_.next_[k]; mark_[n] == mine) {
                    mark_[n] = 0;
                    piece.push_back(n);
                }
            }
        }
        if (piece.size() < kLeastOfFlat) {
            continue; // Decides nothing
        }
        const auto flat = Explain(piece, {});
        if (!flat || flat->kind != RegionKind::Plane) {
            return decltype(out){};
        }
        for (const auto i : piece) {
            squares += std::pow(flat->Distance(workspace_.points_[i]), 2);
            before += std::pow(shape.Distance(workspace_.points_[i]), 2);
        }
        out.emplace_back(std::move(piece), *flat);
    }
    return out.size() > 1 && std::sqrt(squares) < std::sqrt(before) ? out : decltype(out){};
}

void RegionSearch::TakeShape(const FoundShape& each, const std::vector<std::uint32_t>& who, const SearchOptions& search, bool& isNew) {
    std::vector<std::uint32_t> group;
    for (const auto s : each.samples) {
        if (label_[who[s]] == kNone) {
            group.push_back(who[s]);
        }
    }
    if (group.size() < search.least) {
        return;
    }
    auto shape = Explain(group, each.shape);
    for (int pass = 0; shape && pass < 2; ++pass) {
        group = Grow(*shape, kReach * error_, group);
        shape = group.size() < least_ ? std::nullopt : Explain(group, *shape);
    }
    if (!shape) {
        return;
    }
    if (auto pieces = FlatPieces(group, *shape); !pieces.empty()) {
        for (auto& [piece, flat] : pieces) {
            group = std::move(piece);
            auto whole = Grow(flat, kReach * error_, group); // The cone may have covered only a part of it.
            if (const auto again = Explain(whole, flat); again && again->kind == RegionKind::Plane) {
                flat = *again;
                group = std::move(whole);
            }
            for (const auto i : group) {
                label_[i] = static_cast<int>(shapes_.size());
            }
            shapes_.push_back(flat);
        }
        isNew = true;
        return;
    }
    // A piece of a sculpted surface also looks flat or round for a while. But there, a wider limit takes
    // in more and more of the surface, while a real face ends at its edges.
    auto wide = Grow(*shape, 2.0 * kReach * error_, group);
    const bool isBiased = Bias(group, *shape) > kLittleBias * error_;
    const double most = shape->kind == RegionKind::Plane ? kMostGrowthOfPlane : isBiased ? kMostGrowth
                                                                                         : kMostGrowthOfGood;
    if (static_cast<double>(wide.size()) > most * static_cast<double>(group.size())) {
        return;
    }
    if (isBiased) {
        group = std::move(wide); // The scan has slow waves here, which would leave islands.
    }
    for (const auto i : group) {
        label_[i] = static_cast<int>(shapes_.size());
    }
    shapes_.push_back(*shape);
    isNew = true;
}

std::vector<std::uint32_t> RegionSearch::Grow(const FittedShape& shape, double distance, std::vector<std::uint32_t>& group) {
    const int mine = ++marks_;
    std::vector<std::uint32_t> grown;
    const auto take = [&](std::uint32_t i) {
        if (inside_[i] && label_[i] == kNone && !workspace_.around_[i].crease && mark_[i] != mine &&
            std::abs(shape.Distance(workspace_.around_[i].smooth)) < distance &&
            CosineTo(shape, workspace_.around_[i].smooth, workspace_.around_[i].normal) > kLeastCosine) {
            mark_[i] = mine;
            grown.push_back(i);
        }
    };
    std::for_each(group.begin(), group.end(), take);
    for (std::size_t at = 0; at < grown.size(); ++at) {
        for (std::size_t k = workspace_.firstNext_[grown[at]]; k < workspace_.firstNext_[grown[at] + 1]; ++k) {
            take(workspace_.next_[k]);
        }
    }
    return grown;
}

void RegionSearch::TakeLeftovers() {
    for (std::uint32_t i = 0; i < workspace_.points_.size(); ++i) {
        if (!inside_[i] || label_[i] != kNone || workspace_.around_[i].crease) {
            continue;
        }
        const int mine = static_cast<int>(shapes_.size());
        piece_.assign(1, i);
        label_[i] = mine;
        for (std::size_t at = 0; at < piece_.size(); ++at) {
            for (std::size_t k = workspace_.firstNext_[piece_[at]]; k < workspace_.firstNext_[piece_[at] + 1]; ++k) {
                if (const auto n = workspace_.next_[k]; inside_[n] && label_[n] == kNone && !workspace_.around_[n].crease) {
                    label_[n] = mine;
                    piece_.push_back(n);
                }
            }
        }
        // The search now and then misses a small face that has edges all around.
        const auto shape = piece_.size() < kLeastOfFlat ? std::nullopt : Explain(piece_, {});
        const bool isFlat = shape && shape->kind == RegionKind::Plane;
        shapes_.push_back(shape && (isFlat || piece_.size() >= least_) ? *shape : FittedShape{});
        if (piece_.size() < least_ && !isFlat) {
            for (const auto k : piece_) {
                label_[k] = -2; // Joins a neighbor
            }
            shapes_.pop_back();
        }
    }
}

std::vector<int> RegionSearch::AssignTriangles() {
    // From points to triangles. Those at edges go to the neighbor whose shape is the nearest.
    std::vector<int> of(workspace_.corners_.size(), kNone);
    std::priority_queue<Offer, std::vector<Offer>, std::greater<>> offers;
    const auto badness = [&](std::size_t t, int region) {
        const auto& c = workspace_.corners_[t];
        const auto& shape = shapes_[static_cast<std::size_t>(region)];
        if (shape.kind == RegionKind::Free) {
            return 0.5 * error_;
        }
        const Vec3 middle = Times(Add(Add(workspace_.points_[c[0]], workspace_.points_[c[1]]), workspace_.points_[c[2]]), 1.0 / 3.0);
        return std::abs(shape.Distance(middle));
    };
    const auto isInside = [&](std::size_t t) {
        return inside_[workspace_.corners_[t][0]] && inside_[workspace_.corners_[t][1]] && inside_[workspace_.corners_[t][2]];
    };
    const auto offerFrom = [&](std::size_t t) {
        for (const int n : workspace_.beside_[t]) {
            if (n >= 0 && of[static_cast<std::size_t>(n)] == kNone && isInside(static_cast<std::size_t>(n))) {
                offers.emplace(badness(static_cast<std::size_t>(n), of[t]), static_cast<std::size_t>(n), of[t]);
            }
        }
    };
    for (std::size_t t = 0; t < workspace_.corners_.size(); ++t) {
        const auto& c = workspace_.corners_[t];
        if (label_[c[0]] != kNone && label_[c[0]] == label_[c[1]] && label_[c[1]] == label_[c[2]]) {
            of[t] = label_[c[0]];
        }
    }
    for (std::size_t t = 0; t < workspace_.corners_.size(); ++t) {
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
    workspace_.JoinCrumbs(of, shapes_, error_);
    return of;
}

std::vector<int> ScanMesh::FindIn(const std::vector<char>& inside, const FindOptions& options, double error,
                                  std::vector<FittedShape>& shapes, const Progress& progress) const {
    return RegionSearch(*this, inside, options, error, shapes, progress).Run();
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

/// Finds the flat and round faces of a mesh from a CAD program
class ExactSearch {
public:
    ExactSearch(const ScanMesh& mesh, const FindOptions& options, std::vector<FittedShape>& shapes, const Progress& progress)
        : mesh_(mesh), options_(options), shapes_(shapes), progress_(progress) {}

    std::vector<int> Run();

private:
    using Kind = kernel::MeshFaces::Kind;

    bool IsFlat(int face);
    void FitFaces();
    std::optional<std::vector<int>> SearchRest();
    void JoinCrumbs();

    const ScanMesh& mesh_;
    const FindOptions& options_;
    std::vector<FittedShape>& shapes_;
    const Progress& progress_;
    kernel::MeshFaces faces_;
    std::vector<double> areas_;
    std::vector<std::vector<int>> smooth_;
    std::size_t kFew_ = 4;
    double kMuchLarger_ = 8.0;
    double kLeastFace_ = 0.15; // Even a small hole counts, but not a single splinter
    std::vector<int> now_;
    std::vector<char> known_;
    std::vector<int> group_;
    std::vector<int> of_;
    std::vector<std::size_t> piece_;
    std::vector<std::vector<std::size_t>> crumbs_;
};

std::vector<int> ExactSearch::Run() {
    faces_ = kernel::FindMeshFaces({mesh_.points_, mesh_.corners_});
    mesh_.JoinFlat(faces_, mesh_.ErrorFor(options_));
    if (progress_ && !progress_(0.4)) {
        return {};
    }
    areas_ = std::vector<double>(faces_.kinds.size(), 0.0);
    smooth_ = std::vector<std::vector<int>>(faces_.kinds.size()); // The flat faces that go on without an edge
    std::vector<Vec3> normals(faces_.kinds.size());
    for (std::size_t t = 0; t < mesh_.corners_.size(); ++t) {
        if (faces_.of[t] >= 0) {
            const auto face = static_cast<std::size_t>(faces_.of[t]);
            areas_[face] += mesh_.areas_[t];
            normals[face] = Add(normals[face], mesh_.NormalOf(t), mesh_.areas_[t]);
        }
    }
    for (auto& normal : normals) {
        normal = Unit(normal);
    }
    for (std::size_t t = 0; t < mesh_.corners_.size(); ++t) {
        const int face = faces_.of[t];
        for (const int n : mesh_.beside_[t]) {
            const int other = n < 0 ? kNone : faces_.of[static_cast<std::size_t>(n)];
            if (face >= 0 && other >= 0 && other != face && IsFlat(face) && IsFlat(other) &&
                Dot(normals[static_cast<std::size_t>(face)], normals[static_cast<std::size_t>(other)]) > kSharpCosine) {
                smooth_[static_cast<std::size_t>(face)].push_back(other);
            }
        }
    }
    // The facets of a sculpted surface go on into others of about the same size. A face that was drawn flat
    // has edges around it, or only a few flat neighbors, or is much larger than they are.
    now_ = std::vector<int>(faces_.kinds.size(), kNone);
    known_ = std::vector<char>(faces_.kinds.size(), 0);
    for (std::size_t f = 0; f < faces_.kinds.size(); ++f) {
        auto& beside = smooth_[f];
        std::sort(beside.begin(), beside.end());
        beside.erase(std::unique(beside.begin(), beside.end()), beside.end());
    }
    FitFaces();
    if (auto early = SearchRest()) {
        return std::move(*early);
    }

    // What nothing explains stays together up to the next edge. Crumbs go to the neighbor with the longest side.
    JoinCrumbs();
    return of_;
}

bool ExactSearch::IsFlat(int face) {
    return faces_.kinds[static_cast<std::size_t>(face)] == Kind::Plane;
}

void ExactSearch::FitFaces() {
    for (std::size_t f = 0; f < faces_.kinds.size(); ++f) {
        if (known_[f] != 0) {
            continue;
        }
        group_.assign(1, static_cast<int>(f));
        known_[f] = 1;
        for (std::size_t at = 0; at < group_.size(); ++at) {
            for (const int n : smooth_[static_cast<std::size_t>(group_[at])]) {
                if (known_[static_cast<std::size_t>(n)] == 0) {
                    known_[static_cast<std::size_t>(n)] = 1;
                    group_.push_back(n);
                }
            }
        }
        for (const int member : group_) {
            const auto m = static_cast<std::size_t>(member);
            double around = 0.0;
            for (const int n : smooth_[m]) {
                around += areas_[static_cast<std::size_t>(n)] / static_cast<double>(smooth_[m].size());
            }
            if (areas_[m] > kLeastFace_ * options_.smallest &&
                (group_.size() <= kFew_ || (areas_[m] > options_.smallest && areas_[m] > kMuchLarger_ * around))) {
                now_[m] = static_cast<int>(shapes_.size());
                FittedShape shape;
                switch (faces_.kinds[m]) {
                case Kind::Plane: shape.kind = RegionKind::Plane; break;
                case Kind::Cylinder: shape.kind = RegionKind::Cylinder; break;
                case Kind::Cone: shape.kind = RegionKind::Cone; break;
                case Kind::Ball: shape.kind = RegionKind::Ball; break;
                case Kind::Ring: shape.kind = RegionKind::Ring; break;
                }
                shapes_.push_back(shape);
            }
        }
    }
}

std::optional<std::vector<int>> ExactSearch::SearchRest() {
    of_ = std::vector<int>(mesh_.corners_.size(), kNone);
    std::vector<char> left(mesh_.points_.size(), 0);
    std::size_t open = 0;
    for (std::size_t t = 0; t < mesh_.corners_.size(); ++t) {
        of_[t] = faces_.of[t] < 0 ? kNone : now_[static_cast<std::size_t>(faces_.of[t])];
        if (of_[t] == kNone) {
            for (const auto i : mesh_.corners_[t]) {
                open += left[i] == 0 ? 1 : 0;
                left[i] = 1;
            }
        }
    }

    // Other programs lay an even grid over round faces, which the search for scans finds better.
    constexpr std::size_t kEnoughToSearch = 200;
    if (open > kEnoughToSearch) {
        std::vector<FittedShape> more;
        const auto found = mesh_.FindIn(left, options_, mesh_.ErrorFor(options_), more,
                                        [&](double share) { return !progress_ || progress_(0.4 + 0.6 * share); });
        if (found.empty()) {
            return {};
        }
        const int first = static_cast<int>(shapes_.size());
        for (std::size_t t = 0; t < of_.size(); ++t) {
            if (of_[t] == kNone && found[t] != kNone && more[static_cast<std::size_t>(found[t])].kind != RegionKind::Free) {
                of_[t] = first + found[t];
            }
        }
        shapes_.insert(shapes_.end(), more.begin(), more.end());
    }
    return std::nullopt;
}

void ExactSearch::JoinCrumbs() {
    for (std::size_t start = 0; start < of_.size(); ++start) {
        if (of_[start] != kNone) {
            continue;
        }
        const int mine = static_cast<int>(shapes_.size());
        shapes_.push_back({});
        piece_.assign(1, start);
        of_[start] = mine;
        for (std::size_t at = 0; at < piece_.size(); ++at) {
            const Vec3 normal = mesh_.NormalOf(piece_[at]);
            for (const int n : mesh_.beside_[piece_[at]]) {
                if (n >= 0 && of_[static_cast<std::size_t>(n)] == kNone && Dot(normal, mesh_.NormalOf(static_cast<std::size_t>(n))) > kSharpCosine) {
                    of_[static_cast<std::size_t>(n)] = mine;
                    piece_.push_back(static_cast<std::size_t>(n));
                }
            }
        }
        double area = 0.0;
        for (const auto t : piece_) {
            area += mesh_.areas_[t];
        }
        if (area < options_.smallest) {
            crumbs_.push_back(piece_);
        }
    }
    std::vector<char> isCrumb(shapes_.size(), 0);
    for (const auto& crumb : crumbs_) {
        isCrumb[static_cast<std::size_t>(of_[crumb.front()])] = 1;
    }
    for (bool goesOn = true; goesOn;) { // Crumbs beside crumbs wait until those have a place.
        goesOn = false;
        for (const auto& crumb : crumbs_) {
            const int mine = of_[crumb.front()];
            if (isCrumb[static_cast<std::size_t>(mine)] == 0) {
                continue;
            }
            std::map<int, double> sides;
            for (const auto t : crumb) {
                for (std::size_t side = 0; side < 3; ++side) {
                    const int other = mesh_.beside_[t][side] < 0 ? kNone : of_[static_cast<std::size_t>(mesh_.beside_[t][side])];
                    if (other != kNone && isCrumb[static_cast<std::size_t>(other)] == 0) {
                        sides[other] += Norm(Minus(mesh_.points_[mesh_.corners_[t][side]], mesh_.points_[mesh_.corners_[t][(side + 1) % 3]]));
                    }
                }
            }
            const auto longest = std::max_element(sides.begin(), sides.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            if (longest != sides.end()) {
                for (const auto t : crumb) {
                    of_[t] = longest->first;
                }
                goesOn = true;
            }
        }
    }
}

std::vector<int> ScanMesh::FindExact(const FindOptions& options, std::vector<FittedShape>& shapes, const Progress& progress) const {
    return ExactSearch(*this, options, shapes, progress).Run();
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

} // namespace spark3d::scan
