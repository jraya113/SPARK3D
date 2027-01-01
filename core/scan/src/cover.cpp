// Finds a surface for every place of a scan that has none yet.
#include "spark3d/scan/cover.hpp"
#include "in_parts.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/scan/freeform.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <unordered_set>
#include <utility>

namespace spark3d::scan {

using kernel::MeshCover;

namespace {

std::optional<MeshCover> CoverOf(const ExactSurface &surface,
                                 const std::vector<Vec3> &places) {
  const auto &shape = surface.shape;
  MeshCover cover;
  cover.place = {shape.origin, shape.axis, surface.xAxis};
  cover.radius = shape.radius;
  cover.tubeRadius = shape.tubeRadius;
  cover.halfAngle = shape.halfAngle;
  switch (shape.kind) {
  case RegionKind::Plane:
    cover.kind = MeshCover::Kind::Plane;
    break;
  case RegionKind::Cylinder:
    cover.kind = MeshCover::Kind::Cylinder;
    break;
  case RegionKind::Ball:
    cover.kind = MeshCover::Kind::Ball;
    break;
  case RegionKind::Ring:
    cover.kind = MeshCover::Kind::Ring;
    break;
  case RegionKind::Cone: {
    cover.kind = MeshCover::Kind::Cone;
    cover.radius = 0.0; // At its tip
    double ahead = 0.0;
    for (const auto &p : places) {
      ahead += Dot(Minus(p, shape.origin), shape.axis);
    }
    if (ahead < 0.0) {
      cover.place.normal = Times(shape.axis, -1.0);
    }
    break;
  }
  case RegionKind::Free:
    return std::nullopt;
  }
  return cover;
}

} // namespace

/// Covers a whole scan with surfaces
class CoverMaking {
public:
    CoverMaking(const ScanMesh& mesh, const Regions& regions, Covering given, double within, const Progress& progress)
        : mesh_(mesh), regions_(regions), given_(std::move(given)), within_(within), progress_(progress) {}

    Result<Covering> Run();

private:
    using Out = Result<Covering>;

    void Take(const std::vector<int>& triangles, MeshCover cover);
    void TakeExactFaces();
    void FindPieces();
    double AreaOf(const std::vector<int>& triangles);
    std::string FitPieces();

    const ScanMesh& mesh_;
    const Regions& regions_;
    Covering given_;
    double within_;
    const Progress& progress_;
    double limit_ = 0.0;
    typename std::remove_reference<Covering&>::type out_;
    std::vector<std::vector<int>> open_;
    std::vector<double> all_;
    std::vector<double> left_;
    std::vector<int> outside_; // In no region
    std::vector<std::vector<int>> rest_;
    std::vector<std::vector<int>> pieces_;
    std::size_t kTooFew_ = 6;
    std::size_t kFew_ = 24; // Triangles
    double toDo_ = 0.0;
    double done_ = 0.0;
};

Result<Covering> CoverMaking::Run() {
    if (regions_.of.size() != mesh_.corners_.size() ||
        given_.of.size() != mesh_.corners_.size()) {
        return Out::Failure("The regions do not belong to this scan");
    }
    limit_ = within_ > 0.0 ? within_ : mesh_.UsualError();
    out_ = std::move(given_);

    open_ = std::vector<std::vector<int>>(regions_.regions.size());
    all_ = std::vector<double>(open_.size(), 0.0);
    left_ = std::vector<double>(open_.size(), 0.0);
    TakeExactFaces();
    std::move(open_.begin(), open_.end(), std::back_inserter(rest_));

    FindPieces();
    while (!pieces_.empty()) {
        if (const std::string problem = FitPieces(); !problem.empty()) {
            return Out::Failure(problem);
        }
    }
    mesh_.CoverFlat(out_, 2.0 * limit_);
    return Out::Success(std::move(out_));
}

void CoverMaking::Take(const std::vector<int>& triangles, MeshCover cover) {
    for (const int t : triangles) {
        out_.of[static_cast<std::size_t>(t)] = static_cast<int>(out_.covers.size());
    }
    out_.covers.push_back(std::move(cover));
}

void CoverMaking::TakeExactFaces() {
    for (std::size_t t = 0; t < mesh_.corners_.size(); ++t) {
        const int region = regions_.of[t];
        const bool isIn = region >= 0 && region < static_cast<int>(open_.size());
        if (isIn) {
            all_[static_cast<std::size_t>(region)] += mesh_.areas_[t];
        }
        if (out_.of[t] < 0) {
            (isIn ? open_[static_cast<std::size_t>(region)] : outside_)
                .push_back(static_cast<int>(t));
            if (isIn) {
                left_[static_cast<std::size_t>(region)] += mesh_.areas_[t];
            }
        }
    }

    // Exact shapes first. A little of a region can be too far from its shape.
    rest_ = std::vector<std::vector<int>>{std::move(outside_)};
    for (const auto& surface : mesh_.Exact(regions_, {})) {
        const auto r = static_cast<std::size_t>(surface.region);
        if (left_[r] < 0.5 * all_[r]) {
            continue; // One of the given surfaces has most of it.
        }
        std::vector<Vec3> places;
        std::size_t off = 0;
        for (const int t : open_[r]) {
            for (const auto p : mesh_.corners_[static_cast<std::size_t>(t)]) {
                places.push_back(mesh_.points_[p]);
                off +=
                    std::abs(surface.shape.Distance(mesh_.points_[p])) > 2.0 * limit_ ? 1 : 0;
            }
        }
        constexpr double kMostOff = 0.05;
        const auto cover = CoverOf(surface, places);
        if (!cover || places.empty() ||
            static_cast<double>(off) >
                kMostOff * static_cast<double>(places.size())) {
            continue;
        }
        const auto fits = [&](const Vec3& p) {
            return std::abs(surface.shape.Distance(p)) < 3.0 * limit_;
        };
        std::vector<int> in;
        std::vector<int> away;
        for (const int t : open_[r]) {
            const auto& corner = mesh_.corners_[static_cast<std::size_t>(t)];
            bool isNear = true;
            for (std::size_t i = 0; i < 3 && isNear; ++i) {
                const Vec3& a = mesh_.points_[corner[i]];
                const Vec3& b = mesh_.points_[corner[(i + 1) % 3]];
                isNear = fits(a) && fits(Times(Add(a, b), 0.5));
            }
            (isNear ? in : away).push_back(t);
        }
        Take(in, *cover);
        open_[r] = std::move(away);
    }
}

void CoverMaking::FindPieces() {
    // Smooth surfaces for the others. A piece that none follows is divided again
    // and again.
    for (const auto& part : rest_) {
        if (!part.empty()) {
            auto divided = mesh_.FreePieces(part);
            std::move(divided.begin(), divided.end(), std::back_inserter(pieces_));
        }
    }
      // Triangles

    for (const auto& piece : pieces_) {
        toDo_ += AreaOf(piece);
    }
}

double CoverMaking::AreaOf(const std::vector<int>& triangles) {
    double sum = 0.0;
    for (const int t : triangles) {
        sum += mesh_.areas_[static_cast<std::size_t>(t)];
    }
    return sum;
}

std::string CoverMaking::FitPieces() {
    struct Found {
      std::optional<kernel::HeightSurface> surface;
      std::vector<std::vector<int>> halves;
    };
    std::vector<Found> found(pieces_.size());
    std::atomic<std::size_t> next{0};
    constexpr std::size_t kMostThreads = 16;
    InParts(kMostThreads, [&](std::size_t, std::size_t) {
        for (std::size_t i = next++; i < pieces_.size(); i = next++) {
            const auto& piece = pieces_[i];
            if (piece.size() < kTooFew_) {
                continue;
            }
            FreeformOptions options;
            options.within = limit_;
            options.meeting = Meeting::Apart;
            auto fit = mesh_.FitFreeform(piece, {}, options);
        // Hardly any triangles are often a corner that was cut off. A rough
        // surface is still better than facets.
            if (fit && (fit.value.keepsLimit ||
                        (piece.size() < kFew_ && fit.value.most < 3.0 * limit_))) {
                found[i].surface = std::move(fit.value.surface.surface);
            } else if (piece.size() >= kFew_) {
                found[i].halves = mesh_.Halves(piece);
            }
        }
    });
    std::vector<std::vector<int>> smaller;
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (found[i].halves.size() > 1) {
            std::move(found[i].halves.begin(), found[i].halves.end(),
                      std::back_inserter(smaller));
            continue;
        }
        done_ += AreaOf(pieces_[i]);
        if (found[i].surface) {
            MeshCover cover;
            cover.kind = MeshCover::Kind::Heights;
            cover.heights = std::move(*found[i].surface);
            Take(pieces_[i], std::move(cover));
        }
    }
    pieces_ = std::move(smaller);
    if (progress_ && !progress_(toDo_ > 0.0 ? done_ / toDo_ : 1.0)) {
        return "Cancelled";
    }
    return {};
}

Result<Covering> ScanMesh::CoverAll(const Regions& regions, Covering given,
                                    double within,
                                    const Progress& progress) const {
    return CoverMaking(*this, regions, std::move(given), within, progress).Run();
}

void ScanMesh::CoverFlat(Covering &out, double most) const {
  std::vector<int> open;
  for (std::size_t t = 0; t < corners_.size(); ++t) {
    if (out.of[t] < 0) {
      open.push_back(static_cast<int>(t));
    }
  }
  std::stable_sort(open.begin(), open.end(), [this](int a, int b) {
    return areas_[static_cast<std::size_t>(a)] >
           areas_[static_cast<std::size_t>(b)];
  });
  const auto areaVector = [this](int t) {
    const auto &[a, b, c] = corners_[static_cast<std::size_t>(t)];
    return Cross(Minus(points_[b], points_[a]), Minus(points_[c], points_[a]));
  };
  constexpr double kLeastFacing =
      0.3; // Triangles that face away would fold over on the plane.
  constexpr std::size_t kMostTriangles = 400;
  for (const int seed : open) {
    Vec3 sum = areaVector(seed);
    if (out.of[static_cast<std::size_t>(seed)] >= 0 || !(Norm(sum) > 0.0)) {
      continue;
    }
    Vec3 normal = Unit(sum);
    double level =
        Dot(points_[corners_[static_cast<std::size_t>(seed)][0]], normal);
    std::vector<int> group{seed};
    std::unordered_set<int> seen{seed};
    for (std::size_t k = 0; k < group.size() && group.size() < kMostTriangles;
         ++k) {
      for (const int next : beside_[static_cast<std::size_t>(group[k])]) {
        if (next < 0 || out.of[static_cast<std::size_t>(next)] >= 0 ||
            seen.contains(next)) {
          continue;
        }
        const Vec3 own = areaVector(next);
        if (Dot(own, normal) < kLeastFacing * Norm(own)) {
          continue;
        }
        const Vec3 both = Add(sum, own), turned = Unit(both);
        double low = std::numeric_limits<double>::max(),
               high = std::numeric_limits<double>::lowest();
        group.push_back(next);
        for (const int t : group) {
          for (const auto p : corners_[static_cast<std::size_t>(t)]) {
            const double height = Dot(points_[p], turned);
            low = std::min(low, height);
            high = std::max(high, height);
          }
        }
        if (high - low >= 2.0 * most) {
          group.pop_back();
          continue;
        }
        seen.insert(next);
        sum = both;
        normal = turned;
        level = 0.5 * (low + high);
      }
    }
    if (group.size() < 2) {
      continue; // As good as the facet itself
    }
    MeshCover cover;
    const Vec3 &start = points_[corners_[static_cast<std::size_t>(seed)][0]];
    cover.place = {Add(start, normal, level - Dot(start, normal)), normal,
                   SquareTo(normal)};
    for (const int t : group) {
      out.of[static_cast<std::size_t>(t)] = static_cast<int>(out.covers.size());
    }
    out.covers.push_back(cover);
  }
}

} // namespace spark3d::scan
