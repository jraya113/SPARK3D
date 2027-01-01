// A solid that follows a scan: exact and freeform surfaces where they fit, and
// flat facets for the rest.
#include "spark3d/document/scan_cover.hpp"

#include "spark3d/document/free_surfaces.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/solid_on_mesh.hpp"
#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/scan/regions.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace spark3d::document {

using kernel::MeshCover;
using kernel::Shape;
using kernel::Vec3;
using nlohmann::json;

namespace {

constexpr int kFormat = 1;
constexpr int kKinds = 6;
constexpr int kMostPieces = 4096; // Of a height surface, along each side
constexpr double kMostSize = 1.0e9;

std::vector<double> NumbersOf(const MeshCover &cover) {
  const bool isFree = cover.kind == MeshCover::Kind::Heights;
  const auto &place = isFree ? cover.heights.place : cover.place;
  std::vector<double> out{static_cast<double>(cover.kind)};
  for (const Vec3 &v : {place.origin, place.normal, place.xDir}) {
    out.insert(out.end(), {v.x, v.y, v.z});
  }
  if (isFree) {
    const auto &h = cover.heights;
    out.insert(out.end(), {h.fromX, h.fromY, h.stepX, h.stepY,
                           static_cast<double>(h.piecesX),
                           static_cast<double>(h.piecesY)});
    out.insert(out.end(), h.heights.begin(), h.heights.end());
  } else {
    out.insert(out.end(), {cover.radius, cover.tubeRadius, cover.halfAngle});
  }
  return out;
}

bool IsFrame(const kernel::Plane3 &place) {
  const auto dot = [](const Vec3 &a, const Vec3 &b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
  };
  constexpr double kOff = 1.0e-6;
  return std::abs(dot(place.normal, place.normal) - 1.0) < kOff &&
         std::abs(dot(place.xDir, place.xDir) - 1.0) < kOff &&
         std::abs(dot(place.normal, place.xDir)) < kOff;
}

/// The files of others can hold anything, so nothing is used unchecked.
std::optional<MeshCover> CoverFrom(const json &numbers) {
  std::vector<double> v;
  for (const auto &each : numbers) {
    v.push_back(each.get<double>());
    if (!std::isfinite(v.back()) || std::abs(v.back()) > kMostSize) {
      return std::nullopt;
    }
  }
  if (v.size() < 13 || v[0] < 0.0 || v[0] >= kKinds) {
    return std::nullopt;
  }
  MeshCover cover;
  cover.kind = static_cast<MeshCover::Kind>(static_cast<int>(v[0]));
  const kernel::Plane3 place{
      {v[1], v[2], v[3]}, {v[4], v[5], v[6]}, {v[7], v[8], v[9]}};
  if (!IsFrame(place)) {
    return std::nullopt;
  }
  if (cover.kind != MeshCover::Kind::Heights) {
    cover.place = place;
    cover.radius = v[10];
    cover.tubeRadius = v[11];
    cover.halfAngle = v[12];
    const bool isRound = cover.kind == MeshCover::Kind::Cylinder ||
                         cover.kind == MeshCover::Kind::Ball ||
                         cover.kind == MeshCover::Kind::Ring;
    const bool isRight =
        v.size() == 13 && cover.radius >= 0.0 &&
        (!isRound || cover.radius > 0.0) &&
        (cover.kind != MeshCover::Kind::Ring || cover.tubeRadius > 0.0) &&
        (cover.kind != MeshCover::Kind::Cone ||
         (cover.halfAngle > 0.0 && cover.halfAngle < 1.5707));
    return isRight ? std::optional(cover) : std::nullopt;
  }
  auto &h = cover.heights;
  if (v.size() < 17 || v[14] < 1.0 || v[14] > kMostPieces || v[15] < 1.0 ||
      v[15] > kMostPieces) {
    return std::nullopt;
  }
  h.place = place;
  h.fromX = v[10];
  h.fromY = v[11];
  h.stepX = v[12];
  h.stepY = v[13];
  h.piecesX = static_cast<int>(v[14]);
  h.piecesY = static_cast<int>(v[15]);
  h.heights.assign(v.begin() + 16, v.end());
  const auto count = static_cast<std::size_t>(h.piecesX + 3) *
                     static_cast<std::size_t>(h.piecesY + 3);
  return h.stepX > 0.0 && h.stepY > 0.0 && h.heights.size() == count
             ? std::optional(std::move(cover))
             : std::nullopt;
}

/// The body of a surface, if something can be learned from it
struct Given {
  std::string bodyId;
  MeshCover cover;
  meshedit::DistanceField field;
  std::vector<int> triangles; // Of a freeform surface: those it was fitted to
};

std::vector<Given> GivenOf(const ICommandSession &session,
                           const std::vector<std::string> &bodyIds,
                           const kernel::Triangles &mesh, double reach) {
  const auto features = session.ListFeatures();
  std::vector<Given> all;
  for (const auto &id : bodyIds) {
    const auto shape = session.GetBodyShape(id);
    const auto cover = shape ? kernel::CoverOf(shape.value) : std::nullopt;
    const auto own = cover ? kernel::MeshFromShape(shape.value, 0.5 * reach)
                           : kernel::Result<kernel::Triangles>::Failure({});
    if (!own || own.value.corners.empty()) {
      continue;
    }
    std::vector<int> triangles;
    for (const auto &f : features) {
      if (f.outputBodyId == id && f.type == FeatureType::FreeSurface) {
        triangles = TrianglesOfText(mesh, f.text);
      }
    }
    all.push_back(
        {id, *cover, meshedit::DistanceField(own.value), std::move(triangles)});
  }
  return all;
}

/// Some triangles of a mesh by themselves
kernel::Triangles PartOf(const kernel::Triangles &mesh,
                         const std::vector<int> &triangles, std::size_t most) {
  kernel::Triangles part;
  const std::size_t step = std::max<std::size_t>(1, triangles.size() / most);
  for (std::size_t i = 0; i < triangles.size(); i += step) {
    const auto first = static_cast<std::uint32_t>(part.points.size());
    for (const auto p : mesh.corners[static_cast<std::size_t>(triangles[i])]) {
      part.points.push_back(mesh.points[p]);
    }
    part.corners.push_back({first, first + 1, first + 2});
  }
  return part;
}

/// The share of a region that lies on a surface, from 0 to 1
double ShareOn(const kernel::Triangles &part, const Given &surface,
               double tolerance) {
  const auto fits =
      kernel::WithoutMisfits(part, std::vector<int>(part.corners.size(), 0),
                             {surface.cover}, tolerance);
  std::size_t on = 0;
  for (std::size_t t = 0; t < fits.size(); ++t) {
    const auto &[a, b, c] = part.corners[t];
    const Vec3 &p = part.points[a], &q = part.points[b], &r = part.points[c];
    const Vec3 middle{(p.x + q.x + r.x) / 3.0, (p.y + q.y + r.y) / 3.0,
                      (p.z + q.z + r.z) / 3.0};
    const double reach = 4.0 * tolerance;
    on +=
        fits[t] >= 0 &&
                surface.field.NearestTo(middle, 1.01 * reach).distance <= reach
            ? 1U
            : 0U;
  }
  return fits.empty()
             ? 0.0
             : static_cast<double>(on) / static_cast<double>(fits.size());
}

} // namespace

bool IsScanCover(std::string_view text) {
  return !text.empty() && text.front() == '{';
}

std::string TextOf(const ScanCover &cover, const kernel::Triangles &scan) {
  json covers = json::array(), runs = json::array();
  for (const auto &each : cover.covering.covers) {
    covers.push_back(NumbersOf(each));
  }
  const auto &of = cover.covering.of;
  for (std::size_t i = 0; i < of.size();) {
    std::size_t next = i + 1;
    while (next < of.size() && of[next] == of[i]) {
      ++next;
    }
    runs.push_back(of[i]);
    runs.push_back(next - i);
    i = next;
  }
  return json{{"format", kFormat},
              {"bodies", cover.bodies},
              {"mark", MarkOf(scan)},
              {"limit", cover.limit},
              {"tolerance", cover.tolerance},
              {"rough", cover.isRough},
              {"surfaces", std::move(covers)},
              {"runs", std::move(runs)}}
      .dump();
}

std::optional<ScanCover> ScanCoverOf(std::string_view text,
                                     const kernel::Triangles &scan) {
  if (!IsScanCover(text)) {
    return std::nullopt;
  }
  try {
    const auto all = json::parse(text);
    ScanCover out;
    if (package::WholeNumber(all.at("format")) != kFormat ||
        all.at("mark").get<std::uint64_t>() != MarkOf(scan)) {
      return std::nullopt;
    }
    out.limit = all.at("limit").get<double>();
    out.tolerance = all.at("tolerance").get<double>();
    out.isRough = all.at("rough").get<bool>();
    if (!(out.limit > 0.0 && out.limit < kMostSize && out.tolerance > 0.0 &&
          out.tolerance < kMostSize)) {
      return std::nullopt;
    }
    for (const auto &each : all.at("surfaces")) {
      auto cover = CoverFrom(each);
      if (!cover) {
        return std::nullopt;
      }
      out.covering.covers.push_back(std::move(*cover));
    }
    out.bodies = package::WholeNumber<std::size_t>(all.at("bodies"));
    if (out.bodies > out.covering.covers.size()) {
      return std::nullopt;
    }
    const auto &runs = all.at("runs");
    const auto count = static_cast<std::int64_t>(out.covering.covers.size());
    for (std::size_t i = 0; i + 1 < runs.size(); i += 2) {
      const auto surface = package::WholeNumber<std::int64_t>(runs[i]);
      const auto length = package::WholeNumber<std::size_t>(runs[i + 1]);
      if (surface < -1 || surface >= count ||
          length > scan.corners.size() - out.covering.of.size()) {
        return std::nullopt;
      }
      out.covering.of.insert(out.covering.of.end(), length,
                             static_cast<int>(surface));
    }
    return out.covering.of.size() == scan.corners.size()
               ? std::optional(std::move(out))
               : std::nullopt;
  } catch (const json::exception &) {
    return std::nullopt;
  }
}

namespace {

/// Covers a scan with surfaces
class ScanCovering {
public:
    ScanCovering(const ICommandSession& session, const std::string& scanBodyId, const std::vector<std::string>& surfaceBodyIds,
                 const std::function<bool(double)>& progress)
        : session_(session), scanBodyId_(scanBodyId), surfaceBodyIds_(surfaceBodyIds), progress_(progress) {}

    kernel::Result<CoveredScan> Run();

private:
    using Out = kernel::Result<CoveredScan>;

    std::string FindRegions();
    void FitRegions();
    void KeepOwners();

    const ICommandSession& session_;
    const std::string& scanBodyId_;
    const std::vector<std::string>& surfaceBodyIds_;
    const std::function<bool(double)>& progress_;
    kernel::Triangles mesh_;
    std::optional<scan::ScanMesh> scan_;
    double kForRegions_ = 0.3; // The share of the time, roughly
    scan::Regions regions_;
    CoveredScan out_;
    ScanCover* cover_ = nullptr;
    std::vector<Given> given_;
    std::vector<int> ownerOf_;
    std::vector<std::vector<int>> inRegion_;
};

kernel::Result<CoveredScan> ScanCovering::Run() {
    const auto body = session_.GetBodyShape(scanBodyId_);
    if (!body || !kernel::IsMesh(body.value)) {
        return Out::Failure(body ? "The scan has to be a mesh" : body.error);
    }
    mesh_ = kernel::TrianglesOf(body.value);
    scan_.emplace(mesh_);
    if (const std::string problem = FindRegions(); !problem.empty()) {
        return Out::Failure(problem);
    }
    FitRegions();
    KeepOwners();

    auto covered = scan_->CoverAll(
        regions_, std::move(cover_->covering), cover_->limit, [&](double share) {
            return !progress_ || progress_(kForRegions_ + (1.0 - kForRegions_) * share);
        });
    if (!covered) {
        return Out::Failure(covered.error);
    }
    auto& [of, covers] = covered.value;
    of = kernel::WithoutMisfits(mesh_, std::move(of), covers, cover_->tolerance);
    if (cover_->isRough) { // What does not fit even without the errors of the
                         // scanner stays open.
        const auto moved =
            kernel::MovedOnto(mesh_, of, covers, {cover_->tolerance, true});
        of =
            kernel::WithoutMisfits(moved, std::move(of), covers, 4.0 * cover_->limit);
    }
    cover_->covering = std::move(covered.value);
    return Out::Success(std::move(out_));
}

std::string ScanCovering::FindRegions() {
    if (auto stored = RegionsOf(session_, scanBodyId_, mesh_); !stored.of.empty()) {
        std::vector<std::optional<scan::RegionKind>> kinds;
        for (const int kind : stored.kinds) {
            kinds.emplace_back(static_cast<scan::RegionKind>(kind));
        }
        regions_ = scan_->Fit(std::move(stored.of), kinds);
    } else {
        auto found = scan_->Find({}, [&](double share) {
            return !progress_ || progress_(kForRegions_ * share);
        });
        if (!found) {
            return found.error;
        }
        regions_ = std::move(found.value);
    }

    cover_ = &out_.cover;
    cover_->isRough = !scan_->IsExact();
    cover_->limit = scan_->UsualError();
    // The points of a scanner lie farther from the surface than the surface from
    // the part.
    cover_->tolerance = cover_->isRough
                            ? std::max(6.0 * scan_->Noise(), 4.0 * cover_->limit)
                            : 4.0 * cover_->limit;

    given_ = GivenOf(session_, surfaceBodyIds_, mesh_, cover_->limit);
    ownerOf_ = std::vector<int>(mesh_.corners.size(), -1);
    for (std::size_t g = 0; g < given_.size(); ++g) {
        for (const int t : given_[g].triangles) {
            ownerOf_[static_cast<std::size_t>(t)] = static_cast<int>(g);
        }
    }
    inRegion_ = std::vector<std::vector<int>>(regions_.regions.size());
    for (std::size_t t = 0; t < regions_.of.size(); ++t) {
        if (regions_.of[t] >= 0 && ownerOf_[t] < 0) {
            inRegion_[static_cast<std::size_t>(regions_.of[t])].push_back(
                static_cast<int>(t));
        }
    }
    return {};
}

void ScanCovering::FitRegions() {
    for (const auto& triangles : inRegion_) {
        constexpr std::size_t kEnough = 200;
        const auto part = PartOf(mesh_, triangles, kEnough);
        double most = 0.5; // A surface has to follow more than half of a region.
        int best = -1;
        for (std::size_t g = 0; g < given_.size(); ++g) {
            if (!given_[g].triangles.empty()) {
                continue;
            }
            if (const double share = ShareOn(part, given_[g], cover_->tolerance);
                share > most) {
                most = share;
                best = static_cast<int>(g);
            }
        }
        for (const int t : triangles) {
            ownerOf_[static_cast<std::size_t>(t)] = best;
        }
    }
    std::vector<MeshCover> surfaces;
    for (const auto& each : given_) {
        surfaces.push_back(each.cover);
    }
    ownerOf_ = kernel::WithoutMisfits(mesh_, std::move(ownerOf_), surfaces,
                                      cover_->tolerance);
}

void ScanCovering::KeepOwners() {
    // Only those that are used, in their order
    std::vector<int> placeOf(given_.size(), -1);
    for (const int owner : ownerOf_) {
        if (owner >= 0) {
            placeOf[static_cast<std::size_t>(owner)] = 0;
        }
    }
    for (std::size_t g = 0; g < given_.size(); ++g) {
        if (placeOf[g] == 0) {
            placeOf[g] = static_cast<int>(out_.usedBodyIds.size());
            out_.usedBodyIds.push_back(given_[g].bodyId);
            cover_->covering.covers.push_back(given_[g].cover);
        }
    }
    for (int& owner : ownerOf_) {
        owner = owner >= 0 ? placeOf[static_cast<std::size_t>(owner)] : -1;
    }
    cover_->covering.of = std::move(ownerOf_);
    cover_->bodies = out_.usedBodyIds.size();
}

} // namespace

kernel::Result<CoveredScan>
CoverScan(const ICommandSession& session, const std::string& scanBodyId,
          const std::vector<std::string>& surfaceBodyIds,
          const std::function<bool(double)>& progress) {
    return ScanCovering(session, scanBodyId, surfaceBodyIds, progress).Run();
}

kernel::Result<SolidAlongScan>
MakeSolidAlongScan(const kernel::Triangles &scan, const ScanCover &cover,
                   const std::vector<Shape> &surfaces,
                   const std::vector<std::string> &names,
                   const std::atomic<bool> *stop) {
  using Out = kernel::Result<SolidAlongScan>;
  auto covers = cover.covering.covers;
  if (surfaces.size() != cover.bodies || cover.bodies > covers.size() ||
      names.size() != surfaces.size()) {
    return Out::Failure("The surfaces do not belong to this solid");
  }
  std::vector<char> hasChanged(covers.size(), 0);
  for (std::size_t i = 0; i < surfaces.size(); ++i) {
    const auto now = kernel::CoverOf(surfaces[i]);
    if (!now) {
      return Out::Failure("A surface of the solid is no longer a single flat, "
                          "round or freeform face");
    }
    const auto a = NumbersOf(*now), b = NumbersOf(covers[i]);
    bool isSame = a.size() == b.size();
    for (std::size_t k = 0; k < a.size() && isSame; ++k) {
      isSame = std::abs(a[k] - b[k]) <= 1.0e-7 * std::max(1.0, std::abs(b[k]));
    }
    if (!isSame) {
      hasChanged[i] = 1;
      covers[i] = *now;
    }
  }
  const auto mesh = kernel::MovedOnto(scan, cover.covering.of, covers,
                                      {cover.tolerance, cover.isRough});
  auto of = cover.covering.of;
  if (std::find(hasChanged.begin(), hasChanged.end(), 1) !=
      hasChanged.end()) { // Flat facets fill the way to surfaces that no longer
                          // reach it.
    of = kernel::WithoutMisfits(mesh, std::move(of), covers, 4.0 * cover.limit);
  }
  kernel::CoverSpec spec;
  spec.tolerance = cover.limit;
  auto made = kernel::SolidOnMesh(mesh, of, covers, spec, stop);
  if (!made) {
    return Out::Failure(made.error);
  }
  for (std::size_t i = 0; i < covers.size(); ++i) {
    if (hasChanged[i] != 0 && made.value.failed[i] != 0) {

      return Out::Failure(
          "The solid can't follow a surface that has changed this much");
    }
  }
  SolidAlongScan out;
  out.facets = made.value.facets;
  out.of = std::move(made.value.of);
  out.solid.shape = made.value.shape;
  if (const auto volume =
          kernel::KernelAdapter::ComputeVolume(out.solid.shape)) {
    out.solid.volume = volume.value;
  }
  std::vector<std::string> from;
  for (const int c : made.value.faceCovers) {
    from.push_back(c < 0 ? "facet"
                   : static_cast<std::size_t>(c) < names.size()
                       ? names[static_cast<std::size_t>(c)]
                       : "scan" + std::to_string(c));
  }
  kernel::NameBySurfaces(out.solid, std::move(from));
  return Out::Success(std::move(out));
}

} // namespace spark3d::document
