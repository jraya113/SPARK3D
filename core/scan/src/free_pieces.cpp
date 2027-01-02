// Divides freeform parts of a scan into pieces that can be seen from one side as a whole.
#include "spark3d/scan/regions.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace spark3d::scan {

namespace {

constexpr double kLeastSlant = 0.42;  // 65 degrees: steeper than that, a small error to the side is a large one in height
constexpr double kMostHidden = 0.005; // Of the area
constexpr double kSharpCosine = 0.89; // 27 degrees between two triangles are an edge.
constexpr double kSmallPiece = 0.03;  // Of the area that is divided

/// By triangle: its number in `triangles`, or -1.
std::vector<int> PlacesIn(const std::vector<int>& triangles, std::size_t count) {
    std::vector<int> at(count, -1);
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        at[static_cast<std::size_t>(triangles[i])] = static_cast<int>(i);
    }
    return at;
}

} // namespace

std::pair<Vec3, double> ScanMesh::ViewOf(const std::vector<int>& triangles) const {
    Vec3 way{};
    double area = 0.0;
    std::vector<std::pair<Vec3, double>> normals;
    normals.reserve(triangles.size());
    for (const int each : triangles) {
        const auto t = static_cast<std::size_t>(each);
        if (areas_[t] > 0.0) {
            normals.emplace_back(NormalOf(t), areas_[t]);
            way = Add(way, normals.back().first, areas_[t]);
            area += areas_[t];
        }
    }
    way = Unit(way);
    // Turns to the sides that are seen at the flattest angle.
    for (int pass = 0; pass < 40; ++pass) {
        Vec3 pull{};
        double weights = 0.0;
        for (const auto& [normal, size] : normals) {
            const double away = 1.0 - Dot(normal, way);
            const double weight = size * away * away * away;
            pull = Add(pull, normal, weight);
            weights += weight;
        }
        if (!(weights > 0.0)) {
            break;
        }
        way = Unit(Add(way, pull, 0.2 / weights));
    }
    double hidden = 0.0;
    for (const auto& [normal, size] : normals) {
        hidden += Dot(normal, way) < kLeastSlant ? size : 0.0;
    }
    return {way, area > 0.0 ? hidden / area : 1.0};
}

bool ScanMesh::IsOnePiece(const std::vector<int>& triangles) const {
    const auto [way, hidden] = ViewOf(triangles);
    if (hidden > kMostHidden) {
        return false;
    }
    // Like the turns of a spiral stair, parts can lie above each other although each of them looks up.
    const Vec3 x = SquareTo(way), y = Cross(way, x);
    std::vector<std::array<double, 4>> spots; // X, Y, height, area
    std::array<double, 2> low{1.0e300, 1.0e300}, high{-1.0e300, -1.0e300};
    for (const int each : triangles) {
        const auto t = static_cast<std::size_t>(each);
        const auto& c = corners_[t];
        const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
        spots.push_back({Dot(middle, x), Dot(middle, y), Dot(middle, way), areas_[t]});
        for (std::size_t k = 0; k < 2; ++k) {
            low[k] = std::min(low[k], spots.back()[k]);
            high[k] = std::max(high[k], spots.back()[k]);
        }
    }
    constexpr int kCells = 60;
    const double cell = std::max(high[0] - low[0], high[1] - low[1]) / kCells;
    if (!(cell > 0.0)) {
        return true;
    }
    std::vector<std::array<double, 3>> cells(static_cast<std::size_t>((kCells + 1) * (kCells + 1)), {1.0e300, -1.0e300, 0.0});
    double area = 0.0;
    for (const auto& spot : spots) {
        const auto at = static_cast<std::size_t>((spot[0] - low[0]) / cell) * (kCells + 1) + static_cast<std::size_t>((spot[1] - low[1]) / cell);
        cells[at][0] = std::min(cells[at][0], spot[2]);
        cells[at][1] = std::max(cells[at][1], spot[2]);
        cells[at][2] += spot[3];
        area += spot[3];
    }
    double doubled = 0.0;
    for (const auto& each : cells) {
        doubled += each[1] - each[0] > 4.5 * cell ? each[2] : 0.0; // More than the steepest slope across a cell
    }
    return doubled < 0.01 * area;
}

/// Divides triangles into two groups that lie together
class Halving {
public:
    Halving(const ScanMesh& mesh, const std::vector<int>& triangles) : mesh_(mesh), triangles_(triangles) {}

    std::vector<std::vector<int>> Run();

private:
    // Two groups with similar places and directions each
    using Spot = std::array<double, 6>;

    static double Apart(const Spot& a, const Spot& b);
    std::array<double, 6> Farthest(const Spot& from);
    void MoveCenters();
    void JoinPieces();

    const ScanMesh& mesh_;
    const std::vector<int>& triangles_;
    std::vector<Spot> spots_;
    std::array<Spot, 2> middles_;
    std::vector<int> side_;
    std::vector<int> at_;
    std::vector<int> piece_;
    std::vector<std::vector<int>> pieces_;
    std::vector<double> areas_;
    double area_ = 0.0;
};

std::vector<std::vector<int>> Halving::Run() {
    spots_.reserve(triangles_.size());
    Vec3 low{1.0e300, 1.0e300, 1.0e300};
    Vec3 high{-1.0e300, -1.0e300, -1.0e300};
    for (const int each : triangles_) {
        const Vec3& p = mesh_.points_[mesh_.corners_[static_cast<std::size_t>(each)][0]];
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const double scale = 1.5 / std::max(Norm(Minus(high, low)), 1.0e-300);
    for (const int each : triangles_) {
        const auto t = static_cast<std::size_t>(each);
        const Vec3& p = mesh_.points_[mesh_.corners_[t][0]];
        const Vec3 n = mesh_.NormalOf(t);
        spots_.push_back({n.x, n.y, n.z, scale * p.x, scale * p.y, scale * p.z});
    }
    middles_ = std::array<Spot, 2>{Farthest(spots_.front()), {}};
    middles_[1] = Farthest(middles_[0]);
    side_ = std::vector<int>(triangles_.size(), 0);
    MoveCenters();
    // Every connected part is a piece of its own, and crumbs join the piece beside them.
    piece_ = std::vector<int>(triangles_.size(), -1);
    JoinPieces();
    std::vector<std::vector<int>> out;
    for (const auto& group : pieces_) {
        if (!group.empty()) {
            out.emplace_back();
            for (const int i : group) {
                out.back().push_back(triangles_[static_cast<std::size_t>(i)]);
            }
        }
    }
    return out;
}

double Halving::Apart(const Spot& a, const Spot& b) {
    double sum = 0.0;
    for (std::size_t k = 0; k < a.size(); ++k) {
        sum += (a[k] - b[k]) * (a[k] - b[k]);
    }
    return sum;
}

std::array<double, 6> Halving::Farthest(const Spot& from) {
    return *std::max_element(spots_.begin(), spots_.end(), [&](const Spot& a, const Spot& b) { return Apart(a, from) < Apart(b, from); });
}

void Halving::MoveCenters() {
    for (int pass = 0; pass < 30; ++pass) {
        std::array<Spot, 2> sums{};
        std::array<double, 2> weights{};
        for (std::size_t i = 0; i < spots_.size(); ++i) {
            side_[i] = Apart(spots_[i], middles_[1]) < Apart(spots_[i], middles_[0]) ? 1 : 0;
            const auto s = static_cast<std::size_t>(side_[i]);
            const double area = mesh_.areas_[static_cast<std::size_t>(triangles_[i])];
            weights[s] += area;
            for (std::size_t k = 0; k < sums[s].size(); ++k) {
                sums[s][k] += area * spots_[i][k];
            }
        }
        for (std::size_t s = 0; s < 2; ++s) {
            for (auto& value : sums[s]) {
                value /= std::max(weights[s], 1.0e-300);
            }
            middles_[s] = weights[s] > 0.0 ? sums[s] : middles_[s];
        }
    }
    // The line between them gets straighter when each triangle does as its neighbors do.
    at_ = PlacesIn(triangles_, mesh_.corners_.size());
    for (int pass = 0; pass < 12; ++pass) {
        const auto before = side_;
        for (std::size_t i = 0; i < triangles_.size(); ++i) {
            int ones = 0;
            int all = 0;
            for (const int n : mesh_.beside_[static_cast<std::size_t>(triangles_[i])]) {
                if (n >= 0 && at_[static_cast<std::size_t>(n)] >= 0) {
                    ones += before[static_cast<std::size_t>(at_[static_cast<std::size_t>(n)])];
                    ++all;
                }
            }
            side_[i] = 2 * ones > all ? 1 : 2 * ones < all ? 0
                                                           : before[i];
        }
    }
}

void Halving::JoinPieces() {
    for (std::size_t start = 0; start < triangles_.size(); ++start) {
        if (piece_[start] >= 0) {
            continue;
        }
        const int mine = static_cast<int>(pieces_.size());
        std::vector<int> group{static_cast<int>(start)};
        piece_[start] = mine;
        areas_.push_back(0.0);
        for (std::size_t k = 0; k < group.size(); ++k) {
            const auto i = static_cast<std::size_t>(group[k]);
            areas_.back() += mesh_.areas_[static_cast<std::size_t>(triangles_[i])];
            for (const int n : mesh_.beside_[static_cast<std::size_t>(triangles_[i])]) {
                const int other = n < 0 ? -1 : at_[static_cast<std::size_t>(n)];
                if (other >= 0 && piece_[static_cast<std::size_t>(other)] < 0 && side_[static_cast<std::size_t>(other)] == side_[i]) {
                    piece_[static_cast<std::size_t>(other)] = mine;
                    group.push_back(other);
                }
            }
        }
        area_ += areas_.back();
        pieces_.push_back(std::move(group));
    }
    for (std::size_t p = 0; p < pieces_.size(); ++p) {
        if (areas_[p] > kSmallPiece * area_) {
            continue;
        }
        std::map<int, double> beside;
        for (const int i : pieces_[p]) {
            for (const int n : mesh_.beside_[static_cast<std::size_t>(triangles_[static_cast<std::size_t>(i)])]) {
                const int other = n < 0 ? -1 : at_[static_cast<std::size_t>(n)];
                if (other >= 0 && piece_[static_cast<std::size_t>(other)] != static_cast<int>(p)) {
                    beside[piece_[static_cast<std::size_t>(other)]] += 1.0;
                }
            }
        }
        const auto most = std::max_element(beside.begin(), beside.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        if (most != beside.end()) {
            const auto to = static_cast<std::size_t>(most->first);
            for (const int i : pieces_[p]) {
                piece_[static_cast<std::size_t>(i)] = most->first;
                pieces_[to].push_back(i);
            }
            areas_[to] += areas_[p];
            pieces_[p].clear();
        }
    }
}

std::vector<std::vector<int>> ScanMesh::Halves(const std::vector<int>& triangles) const {
    return Halving(*this, triangles).Run();
}

bool ScanMesh::IsSharp(std::size_t t, std::size_t n) const {
    return isExact_ && Dot(NormalOf(t), NormalOf(n)) < kSharpCosine;
}

std::vector<std::vector<int>> ScanMesh::SmoothParts(const std::vector<int>& triangles) const {
    const auto at = PlacesIn(triangles, corners_.size());
    const auto isRough = [this](int t) {
        const auto& c = corners_[static_cast<std::size_t>(t)];
        return !isExact_ && std::any_of(c.begin(), c.end(), [this](std::uint32_t i) { return around_[i].crease; });
    };
    std::vector<int> part(triangles.size(), -1);
    std::vector<std::vector<int>> parts;
    const auto grow = [&](std::size_t start, bool alsoRough) {
        const int mine = static_cast<int>(parts.size());
        std::vector<int> group{static_cast<int>(start)};
        part[start] = mine;
        for (std::size_t k = 0; k < group.size(); ++k) {
            const auto t = static_cast<std::size_t>(triangles[static_cast<std::size_t>(group[k])]);
            for (const int n : beside_[t]) {
                const int other = n < 0 ? -1 : at[static_cast<std::size_t>(n)];
                if (other >= 0 && part[static_cast<std::size_t>(other)] < 0 && (alsoRough || !isRough(n)) && !IsSharp(t, static_cast<std::size_t>(n))) {
                    part[static_cast<std::size_t>(other)] = mine;
                    group.push_back(other);
                }
            }
        }
        return group;
    };
    std::vector<int> front;
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        if (part[i] >= 0 || isRough(triangles[i])) {
            continue;
        }
        auto group = grow(i, false);
        if (!isExact_ && group.size() < 60) { // Smooth by chance within a rounded edge
            for (const int k : group) {
                part[static_cast<std::size_t>(k)] = -2;
            }
            continue;
        }
        front.insert(front.end(), group.begin(), group.end());
        parts.push_back(std::move(group));
    }
    // An edge belongs half to each side.
    for (std::size_t k = 0; k < front.size() && !isExact_; ++k) {
        const auto i = static_cast<std::size_t>(front[k]);
        for (const int n : beside_[static_cast<std::size_t>(triangles[i])]) {
            const int other = n < 0 ? -1 : at[static_cast<std::size_t>(n)];
            if (other >= 0 && part[static_cast<std::size_t>(other)] < 0) {
                part[static_cast<std::size_t>(other)] = part[i];
                parts[static_cast<std::size_t>(part[i])].push_back(other);
                front.push_back(other);
            }
        }
    }
    for (auto& each : part) {
        each = std::max(each, -1);
    }
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        if (part[i] < 0) {
            auto group = grow(i, true);
            parts.push_back(std::move(group));
        }
    }
    for (auto& group : parts) {
        for (int& i : group) {
            i = triangles[static_cast<std::size_t>(i)];
        }
    }
    return parts;
}

std::vector<std::vector<int>> ScanMesh::FreePieces(const std::vector<int>& triangles) const {
    std::vector<std::vector<int>> open = SmoothParts(triangles), pieces;
    std::vector<int> smooth(corners_.size(), -1); // By triangle
    for (std::size_t p = 0; p < open.size(); ++p) {
        for (const int t : open[p]) {
            smooth[static_cast<std::size_t>(t)] = static_cast<int>(p);
        }
    }
    const std::size_t mostPieces = open.size() + 200;
    while (!open.empty()) {
        auto piece = std::move(open.back());
        open.pop_back();
        if (piece.empty()) {
            continue;
        }
        if (piece.size() < 8 || open.size() + pieces.size() > mostPieces || IsOnePiece(piece)) {
            pieces.push_back(std::move(piece));
            continue;
        }
        auto halves = Halves(piece);
        if (halves.size() < 2) {
            pieces.push_back(std::move(piece));
            continue;
        }
        std::move(halves.begin(), halves.end(), std::back_inserter(open));
    }
    // Two pieces that also work as one become one again.
    for (bool goesOn = pieces.size() > 1; goesOn;) {
        goesOn = false;
        std::vector<int> of(corners_.size(), -1);
        for (std::size_t p = 0; p < pieces.size(); ++p) {
            for (const int t : pieces[p]) {
                of[static_cast<std::size_t>(t)] = static_cast<int>(p);
            }
        }
        std::set<std::pair<int, int>> pairs;
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            for (const int n : beside_[t]) {
                if (n >= 0 && of[t] >= 0 && of[t] < of[static_cast<std::size_t>(n)] && smooth[t] == smooth[static_cast<std::size_t>(n)]) {
                    pairs.emplace(of[t], of[static_cast<std::size_t>(n)]);
                }
            }
        }
        for (const auto& [a, b] : pairs) {
            auto both = pieces[static_cast<std::size_t>(a)];
            const auto& other = pieces[static_cast<std::size_t>(b)];
            both.insert(both.end(), other.begin(), other.end());
            if (IsOnePiece(both)) {
                pieces[static_cast<std::size_t>(a)] = std::move(both);
                pieces.erase(pieces.begin() + b);
                goesOn = true;
                break;
            }
        }
    }
    const auto areaOf = [this](const std::vector<int>& piece) {
        return std::accumulate(piece.begin(), piece.end(), 0.0, [this](double sum, int t) { return sum + areas_[static_cast<std::size_t>(t)]; });
    };
    for (auto& piece : pieces) {
        std::sort(piece.begin(), piece.end());
    }
    std::stable_sort(pieces.begin(), pieces.end(), [&areaOf](const auto& a, const auto& b) { return areaOf(a) > areaOf(b); });
    return pieces;
}

} // namespace spark3d::scan
