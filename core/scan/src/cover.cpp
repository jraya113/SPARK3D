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

Result<Covering> ScanMesh::CoverAll(const Regions &regions, Covering given,
                                    double within,
                                    const Progress &progress) const {
  using Out = Result<Covering>;
  if (regions.of.size() != corners_.size() ||
      given.of.size() != corners_.size()) {
    return Out::Failure("The regions do not belong to this scan");
  }
  const double limit = within > 0.0 ? within : UsualError();
  auto out = std::move(given);
  const auto take = [&out](const std::vector<int> &triangles, MeshCover cover) {
    for (const int t : triangles) {
      out.of[static_cast<std::size_t>(t)] = static_cast<int>(out.covers.size());
    }
    out.covers.push_back(std::move(cover));
  };

  std::vector<std::vector<int>> open(regions.regions.size());
  std::vector<double> all(open.size(), 0.0), left(open.size(), 0.0);
  std::vector<int> outside; // In no region
  for (std::size_t t = 0; t < corners_.size(); ++t) {
    const int region = regions.of[t];
    const bool isIn = region >= 0 && region < static_cast<int>(open.size());
    if (isIn) {
      all[static_cast<std::size_t>(region)] += areas_[t];
    }
    if (out.of[t] < 0) {
      (isIn ? open[static_cast<std::size_t>(region)] : outside)
          .push_back(static_cast<int>(t));
      if (isIn) {
        left[static_cast<std::size_t>(region)] += areas_[t];
      }
    }
  }

  // Exact shapes first. A little of a region can be too far from its shape.
  std::vector<std::vector<int>> rest{std::move(outside)};
  for (const auto &surface : Exact(regions, {})) {
    const auto r = static_cast<std::size_t>(surface.region);
    if (left[r] < 0.5 * all[r]) {
      continue; // One of the given surfaces has most of it.
    }
    std::vector<Vec3> places;
    std::size_t off = 0;
    for (const int t : open[r]) {
      for (const auto p : corners_[static_cast<std::size_t>(t)]) {
        places.push_back(points_[p]);
        off +=
            std::abs(surface.shape.Distance(points_[p])) > 2.0 * limit ? 1 : 0;
      }
    }
    constexpr double kMostOff = 0.05;
    const auto cover = CoverOf(surface, places);
    if (!cover || places.empty() ||
        static_cast<double>(off) >
            kMostOff * static_cast<double>(places.size())) {
      continue;
    }
    const auto fits = [&](const Vec3 &p) {
      return std::abs(surface.shape.Distance(p)) < 3.0 * limit;
    };
    std::vector<int> in, away;
    for (const int t : open[r]) {
      const auto &corner = corners_[static_cast<std::size_t>(t)];
      bool isNear = true;
      for (std::size_t i = 0; i < 3 && isNear; ++i) {
        const Vec3 &a = points_[corner[i]], &b = points_[corner[(i + 1) % 3]];
        isNear = fits(a) && fits(Times(Add(a, b), 0.5));
      }
      (isNear ? in : away).push_back(t);
    }
    take(in, *cover);
    open[r] = std::move(away);
  }
  std::move(open.begin(), open.end(), std::back_inserter(rest));

  // Smooth surfaces for the others. A piece that none follows is divided again
  // and again.
  std::vector<std::vector<int>> pieces;
  for (const auto &part : rest) {
    if (!part.empty()) {
      auto divided = FreePieces(part);
      std::move(divided.begin(), divided.end(), std::back_inserter(pieces));
    }
  }
  constexpr std::size_t kTooFew = 6, kFew = 24; // Triangles
  const auto areaOf = [this](const std::vector<int> &triangles) {
    double sum = 0.0;
    for (const int t : triangles) {
      sum += areas_[static_cast<std::size_t>(t)];
    }
    return sum;
  };
  double toDo = 0.0, done = 0.0;
  for (const auto &piece : pieces) {
    toDo += areaOf(piece);
  }
  while (!pieces.empty()) {
    struct Found {
      std::optional<kernel::HeightSurface> surface;
      std::vector<std::vector<int>> halves;
    };
    std::vector<Found> found(pieces.size());
    std::atomic<std::size_t> next{0};
    constexpr std::size_t kMostThreads = 16;
    InParts(kMostThreads, [&](std::size_t, std::size_t) {
      for (std::size_t i = next++; i < pieces.size(); i = next++) {
        const auto &piece = pieces[i];
        if (piece.size() < kTooFew) {
          continue;
        }
        FreeformOptions options;
        options.within = limit;
        options.meeting = Meeting::Apart;
        auto fit = FitFreeform(piece, {}, options);
        // Hardly any triangles are often a corner that was cut off. A rough
        // surface is still better than facets.
        if (fit && (fit.value.keepsLimit ||
                    (piece.size() < kFew && fit.value.most < 3.0 * limit))) {
          found[i].surface = std::move(fit.value.surface.surface);
        } else if (piece.size() >= kFew) {
          found[i].halves = Halves(piece);
        }
      }
    });
    std::vector<std::vector<int>> smaller;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      if (found[i].halves.size() > 1) {
        std::move(found[i].halves.begin(), found[i].halves.end(),
                  std::back_inserter(smaller));
        continue;
      }
      done += areaOf(pieces[i]);
      if (found[i].surface) {
        MeshCover cover;
        cover.kind = MeshCover::Kind::Heights;
        cover.heights = std::move(*found[i].surface);
        take(pieces[i], std::move(cover));
      }
    }
    pieces = std::move(smaller);
    if (progress && !progress(toDo > 0.0 ? done / toDo : 1.0)) {
      return Out::Failure("Cancelled");
    }
  }
  CoverFlat(out, 2.0 * limit);
  return Out::Success(std::move(out));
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
