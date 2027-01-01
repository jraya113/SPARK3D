#include "region_fits.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// Finds the faces of a mesh that comes from a CAD program.
namespace spark3d::scan {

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
            return std::vector<int>();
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

} // namespace spark3d::scan
