// Builds the solid of a mesh whose faces are exact or smooth surfaces where
// there are some.
#include "spark3d/kernel/solid_on_mesh.hpp"

#include "mesh_round.hpp"
#include "occt_helpers.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <Geom_BSplineSurface.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_XYZ.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::kernel {

namespace {

Plane3 PlaceOf(const gp_Ax3 &place) {
  const auto &p = place.Location();
  const auto &n = place.Direction();
  const auto &x = place.XDirection();
  return {{p.X(), p.Y(), p.Z()}, {n.X(), n.Y(), n.Z()}, {x.X(), x.Y(), x.Z()}};
}

RoundSurface SurfaceOf(const MeshCover &cover) {
  RoundSurface out;
  const auto &[o, n, x] = cover.kind == MeshCover::Kind::Heights
                              ? cover.heights.place
                              : cover.place;
  out.place = gp_Ax3(gp_Pnt(o.x, o.y, o.z), gp_Dir(n.x, n.y, n.z),
                     gp_Dir(x.x, x.y, x.z));
  out.radius = cover.radius;
  switch (cover.kind) {
  case MeshCover::Kind::Plane:
    out.kind = RoundSurface::Kind::Plane;
    break;
  case MeshCover::Kind::Cylinder:
    out.kind = RoundSurface::Kind::Cylinder;
    break;
  case MeshCover::Kind::Cone:
    out.kind = RoundSurface::Kind::Cone;
    out.second = cover.halfAngle;
    break;
  case MeshCover::Kind::Ball:
    out.kind = RoundSurface::Kind::Sphere;
    break;
  case MeshCover::Kind::Ring:
    out.kind = RoundSurface::Kind::Torus;
    out.second = cover.tubeRadius;
    break;
  case MeshCover::Kind::Heights:
    out.kind = RoundSurface::Kind::Heights;
    out.heights = std::make_shared<HeightSurface>(cover.heights);
    break;
  }
  return out;
}

using Corners = std::array<Index, 3>;
Corners Sorted(Corners corners) {
  std::sort(corners.begin(), corners.end());
  return corners;
}

/// The place nearest to `start` that lies on all of the surfaces, or as nearly
/// as they allow.
gp_Pnt MeetingOf(const std::vector<const RoundSurface *> &surfaces,
                 const gp_Pnt &start) {
  // Surfaces that nearly touch say little about the place along them, so that
  // part is left as it is.
  constexpr double kLeastTurn = 0.02;
  gp_Pnt p = start;
  for (int pass = 0; pass < 30; ++pass) {
    math_Matrix sum(1, 3, 1, 3, 0.0);
    gp_XYZ pull;
    for (const auto *surface : surfaces) {
      const gp_Vec normal = surface->Nearest(p).second;
      for (int i = 1; i <= 3; ++i) {
        for (int k = 1; k <= 3; ++k) {
          sum(i, k) += normal.Coord(i) * normal.Coord(k);
        }
      }
      pull -= normal.XYZ() * surface->Distance(p);
    }
    const math_Jacobi solver(sum);
    if (!solver.IsDone()) {
      break;
    }
    gp_XYZ step;
    for (int i = 1; i <= 3; ++i) {
      if (solver.Value(i) > kLeastTurn) {
        math_Vector way(1, 3);
        solver.Vector(i, way);
        const gp_XYZ along(way(1), way(2), way(3));
        step += along * (along.Dot(pull) / solver.Value(i));
      }
    }
    p.ChangeCoord() += step;
    if (step.Modulus() < 1.0e-11) {
      break;
    }
  }
  return std::isfinite(p.X() + p.Y() + p.Z()) ? p : start;
}

/// Numbers the connected parts of each group anew, because one face is one
/// piece.
int Separate(const ClosedMesh &mesh, std::vector<Index> &groups,
             std::vector<Index> &before) {
  const auto old = groups;
  std::fill(groups.begin(), groups.end(), kNone);
  before.clear();
  std::vector<Index> open;
  for (Index seed = 0; seed < groups.size(); ++seed) {
    if (old[seed] == kNone || groups[seed] != kNone) {
      continue;
    }
    const auto mine = static_cast<Index>(before.size());
    before.push_back(old[seed]);
    groups[seed] = mine;
    open.assign(1, seed);
    while (!open.empty()) {
      const Index t = open.back();
      open.pop_back();
      for (Index half = 3 * t; half < 3 * t + 3; ++half) {
        const Index n = mesh.twins[half] / 3;
        if (groups[n] == kNone && old[n] == old[t]) {
          groups[n] = mine;
          open.push_back(n);
        }
      }
    }
  }
  return static_cast<int>(before.size());
}

double HeightOf(const gp_Pnt &a, const gp_Pnt &b, const gp_Pnt &c) {
  const double longest =
      std::max({a.Distance(b), b.Distance(c), c.Distance(a)});
  return longest > 0.0
             ? gp_Vec(a, b).Crossed(gp_Vec(a, c)).Magnitude() / longest
             : 0.0;
}

/// Triangles whose three corners lie on a line have no direction. Each of them
/// and the one across its longest side are divided the other way.
void TurnNeedles(ClosedMesh &mesh, std::vector<Index> &coverOf) {
  const double least = 8.0 * mesh.tolerance;
  const auto link = [&mesh](Index a, Index b) {
    mesh.twins[a] = b;
    mesh.twins[b] = a;
  };
  constexpr int kPasses = 20;
  bool goesOn = true;
  for (int pass = 0; pass < kPasses && goesOn; ++pass) {
    goesOn = false;
    for (Index t = 0; t < mesh.corners.size(); ++t) {
      const auto lengthOf = [&mesh](Index half) {
        return mesh.points[mesh.From(half)].Distance(
            mesh.points[mesh.To(half)]);
      };
      Index side = 3 * t;
      for (Index half = side + 1; half < 3 * t + 3; ++half) {
        side = lengthOf(half) > lengthOf(side) ? half : side;
      }
      const Index other = mesh.twins[side], n = other / 3;
      const Index a = mesh.From(side), b = mesh.To(side),
                  c = mesh.To(ClosedMesh::Next(side)),
                  d = mesh.To(ClosedMesh::Next(other));
      const auto height = [&mesh](Index i, Index j, Index k) {
        return HeightOf(mesh.points[i], mesh.points[j], mesh.points[k]);
      };
      const double before = height(a, b, c);
      if (before > least || c == d ||
          std::min(height(a, d, c), height(d, b, c)) <=
              1.01 * std::min(before, height(b, a, d))) {
        continue;
      }
      const Index bc = mesh.twins[ClosedMesh::Next(side)],
                  ca = mesh.twins[ClosedMesh::Next(ClosedMesh::Next(side))];
      const Index ad = mesh.twins[ClosedMesh::Next(other)],
                  db = mesh.twins[ClosedMesh::Next(ClosedMesh::Next(other))];
      if (std::any_of(mesh.corners.begin(), mesh.corners.end(),
                      [&](const auto &corners) {
                        return std::count(corners.begin(), corners.end(), c) +
                                   std::count(corners.begin(), corners.end(),
                                              d) ==
                               2;
                      })) {
        continue; // That side is there already.
      }
      mesh.corners[t] = {a, d, c};
      mesh.corners[n] = {d, b, c};
      link(3 * t, ad);
      link(3 * t + 2, ca);
      link(3 * n, db);
      link(3 * n + 1, bc);
      link(3 * t + 1, 3 * n + 2);
      coverOf[t] = coverOf[n];
      goesOn = true;
    }
  }
}

/// Lays flat and round faces over a closed mesh
class SolidCovering {
public:
    SolidCovering(double rounding, const Triangles& in, const std::vector<int>& of, const std::vector<MeshCover>& covers,
                  const CoverSpec& spec, const std::atomic<bool>* stop)
        : rounding_(rounding), in_(in), of_(of), covers_(covers), spec_(spec), stop_(stop) {}

    Result<CoveredSolid> Run();

private:
    using Out = Result<CoveredSolid>;

    void PlaceCovers();
    /// Divides a face that goes around into two that don't, so that it needs no seam. False when it can't help.
    bool Halve(Index place);
    std::string DivideRegions(std::vector<double>& outward, MixedRegions& regions, std::size_t& flatCount,
                              std::vector<Index>& roundPlaces, std::vector<Index>& flatPlaces, std::vector<Index>& flatBefore);
    std::optional<Result<CoveredSolid>> JudgeFaces(const RoundSolid& built, std::size_t flatCount,
                                                   const std::vector<Index>& roundPlaces, const std::vector<Index>& flatPlaces,
                                                   const std::vector<Index>& flatBefore, bool& anyRound, bool& anyFlat,
                                                   std::vector<char>& badFlats);

    double rounding_;
    const Triangles& in_;
    const std::vector<int>& of_;
    const std::vector<MeshCover>& covers_;
    const CoverSpec& spec_;
    const std::atomic<bool>* stop_;
    ClosedMesh mesh_;
    std::vector<std::size_t> cameFrom_;
    std::vector<RoundSurface> surfaces_;
    RoundAccuracy accuracy_;
    std::vector<Index> flatOf_;
    std::vector<FlatRegion> flats_;
    CoveredSolid out_;
    std::vector<Index> places_;
    std::vector<Index> coverOfPlace_;
    std::vector<char> dropped_;
    std::vector<char> plain_;
    std::vector<char> halved_;
};

Result<CoveredSolid> SolidCovering::Run() {
    ClosedGaps gaps;
    if (auto reason = JoinIntoClosedMesh(in_, rounding_, &gaps, mesh_);
        !reason.empty()) {
        return Out::Failure(std::move(reason));
    }
    const auto owners = FindCavities(mesh_);

    PlaceCovers();
    constexpr int kRounds = 30;
    for (int round = 0; round < kRounds; ++round) {
        std::vector<double> outward;
        MixedRegions regions;
        std::size_t flatCount = 0;
        std::vector<Index> roundPlaces;
        std::vector<Index> flatPlaces;
        std::vector<Index> flatBefore;
        if (const std::string problem = DivideRegions(outward, regions, flatCount, roundPlaces, flatPlaces, flatBefore); !problem.empty()) {
            return Out::Failure(problem);
        }
        for (std::size_t r = 0; r < outward.size(); ++r) {
            regions.rounds[r].inward = outward[r] < 0.0;
        }
        auto built = BuildRoundSolid(mesh_, regions, owners, accuracy_);
        bool anyRound = false;
        bool anyFlat = false;
        std::vector<char> badFlats;
        if (auto early = JudgeFaces(built, flatCount, roundPlaces, flatPlaces, flatBefore, anyRound, anyFlat, badFlats)) {
            return std::move(*early);
        }
        if (!spec_.dropBad && std::any_of(dropped_.begin(), dropped_.end(),
                                          [](char d) { return d != 0; })) {
            return Out::Success(std::move(out_));
        }
      // A flat facet fails because of its neighbors, or because it is not really
      // flat.
        if (!anyRound && anyFlat && !TakeApart(mesh_, badFlats, flats_, flatOf_)) {
            for (Index half = 0; half < mesh_.twins.size(); ++half) {
                const Index here = regions.regionOf[half / 3];
                const Index there = regions.regionOf[mesh_.twins[half] / 3];
                if (here < flatCount && there >= flatCount && built.bad[here] != 0) {
                    dropped_[roundPlaces[there - flatCount]] = 1;
                    out_.failed[coverOfPlace_[roundPlaces[there - flatCount]]] = 1;
                    anyRound = true;
                }
            }
            if (!anyRound) {
                break;
            }
        }
        if (!anyRound && !anyFlat) {
            break;
        }
    }
    return Out::Failure("The surfaces do not meet along the edges of the mesh");
}

void SolidCovering::PlaceCovers() {
    // Joining leaves out some triangles and turns others, so they are found again
    // by their corners.
    std::map<Corners, std::size_t> triangleAt;
    {
        std::vector<gp_Pnt> points;
        const auto joined = JoinPoints(in_.points, rounding_, points);
        for (std::size_t t = 0; t < in_.corners.size(); ++t) {
            const auto& [a, b, c] = in_.corners[t];
            triangleAt.insert_or_assign(Sorted({joined[a], joined[b], joined[c]}), t);
        }
    }
    std::vector<Index> coverOf(mesh_.corners.size(), kNone);
    cameFrom_ = std::vector<std::size_t>(mesh_.corners.size(), of_.size());
    for (std::size_t t = 0; t < mesh_.corners.size(); ++t) {
        if (const auto found = triangleAt.find(Sorted(mesh_.corners[t]));
            found != triangleAt.end()) {
            cameFrom_[t] = found->second;
            coverOf[t] =
                of_[found->second] < 0 ? kNone : static_cast<Index>(of_[found->second]);
        }
    }
    TurnNeedles(mesh_, coverOf);
    for (const auto& cover : covers_) {
        surfaces_.push_back(SurfaceOf(cover));
    }
    accuracy_ = RoundAccuracy{std::max(RoundTolerance(mesh_), spec_.tolerance),
                              0.5, 1.5, true};
    flats_ = FindFlatRegions(mesh_, flatOf_);
    out_.failed.assign(covers_.size(), 0);
    places_ = coverOf;
    Separate(mesh_, places_, coverOfPlace_);
    dropped_ = std::vector<char>(coverOfPlace_.size(), 0);
    plain_ = std::vector<char>(coverOfPlace_.size(), 0);
    halved_ = std::vector<char>(coverOfPlace_.size(), 0);
}

bool SolidCovering::Halve(Index place) {
    const auto& surface = surfaces_[coverOfPlace_[place]];
    if (halved_[place] != 0 || !surface.Turns(0)) {
        return false;
    }
    std::vector<Index> sides(mesh_.corners.size(), kNone);
    std::vector<Index> before;
    for (Index t = 0; t < mesh_.corners.size(); ++t) {
        if (places_[t] == place) {
            const auto& [a, b, c] = mesh_.corners[t];
            const gp_Pnt middle((mesh_.points[a].XYZ() + mesh_.points[b].XYZ() +
                                 mesh_.points[c].XYZ()) /
                                3.0);
            sides[t] = surface.Coordinates(middle).first < 0.0 ? 0 : 1;
        }
    }
    const int count = Separate(mesh_, sides, before);
    const auto first = static_cast<Index>(coverOfPlace_.size());
    for (Index t = 0; t < mesh_.corners.size(); ++t) {
        places_[t] =
            sides[t] == kNone || sides[t] == 0 ? places_[t] : first + sides[t] - 1;
    }
    coverOfPlace_.resize(coverOfPlace_.size() + static_cast<std::size_t>(count) -
                             1,
                         coverOfPlace_[place]);
    dropped_.resize(coverOfPlace_.size(), 0);
    plain_.resize(coverOfPlace_.size(), 1);
    halved_.resize(coverOfPlace_.size(), 1);
    halved_[place] = 1;
    return count > 1;
}

std::string SolidCovering::DivideRegions(std::vector<double>& outward, MixedRegions& regions, std::size_t& flatCount,
                                         std::vector<Index>& roundPlaces, std::vector<Index>& flatPlaces,
                                         std::vector<Index>& flatBefore) {
    if (stop_ && *stop_) {
        return "Cancelled";
    }
    flatPlaces = std::vector<Index>(mesh_.corners.size(), kNone);
    for (std::size_t t = 0; t < mesh_.corners.size(); ++t) {
        if (places_[t] == kNone || dropped_[places_[t]] != 0) {
            flatPlaces[t] = flatOf_[t];
        }
    }
    Separate(mesh_, flatPlaces, flatBefore);
    for (const Index f : flatBefore) {
        regions.flats.push_back(flats_[f]);
    }
    flatCount = regions.flats.size();
    std::vector<Index> placeOf(coverOfPlace_.size(), kNone);
    for (Index p = 0; p < coverOfPlace_.size(); ++p) {
        if (dropped_[p] == 0) {
            placeOf[p] = static_cast<Index>(flatCount + roundPlaces.size());
            roundPlaces.push_back(p);
            regions.rounds.push_back(
                {surfaces_[coverOfPlace_[p]], false, {}, plain_[p] != 0});
        }
    }
    if (flatCount + roundPlaces.size() > spec_.maxFaces) {
        return "The solid would have " +
               std::to_string(flatCount + roundPlaces.size()) +
               " faces, and the limit is " +
               std::to_string(spec_.maxFaces);
    }
    outward = std::vector<double>(roundPlaces.size(), 0.0);
    regions.regionOf.resize(mesh_.corners.size());
    for (Index t = 0; t < mesh_.corners.size(); ++t) {
        if (flatPlaces[t] != kNone) {
            regions.regionOf[t] = flatPlaces[t];
            continue;
        }
        const Index r = regions.regionOf[t] = placeOf[places_[t]];
        const auto& [a, b, c] = mesh_.corners[t];
        const gp_XYZ middle =
            (mesh_.points[a].XYZ() + mesh_.points[b].XYZ() + mesh_.points[c].XYZ()) /
            3.0;
        outward[r - flatCount] += mesh_.AreaVector(t).Dot(
            regions.rounds[r - flatCount].surface.Nearest(gp_Pnt(middle)).second);
    }
    return {};
}

std::optional<Result<CoveredSolid>> SolidCovering::JudgeFaces(const RoundSolid& built, std::size_t flatCount,
                                                              const std::vector<Index>& roundPlaces,
                                                              const std::vector<Index>& flatPlaces,
                                                              const std::vector<Index>& flatBefore, bool& anyRound, bool& anyFlat,
                                                              std::vector<char>& badFlats) {
    if (!built.shape.IsNull()) {
        out_.facets = flatCount;
        const ShapeMap faces = SubShapes(built.shape, TopAbs_FACE);
        out_.faceCovers.assign(static_cast<std::size_t>(faces.Extent()), -1);
        for (std::size_t i = flatCount; i < built.faces.size(); ++i) {
            if (const int at = faces.FindIndex(built.faces[i]); at > 0) {
                out_.faceCovers[static_cast<std::size_t>(at) - 1] =
                    static_cast<int>(coverOfPlace_[roundPlaces[i - flatCount]]);
            }
      }
      out_.of = of_;
      for (std::size_t t = 0; t < mesh_.corners.size(); ++t) {
          if (cameFrom_[t] < of_.size() && flatPlaces[t] != kNone) {
              out_.of[cameFrom_[t]] = -1;
          }
      }
      out_.shape = WrapShape(built.shape);
      return Out::Success(std::move(out_));
    }
    anyRound = false;
    anyFlat = false;
    badFlats = std::vector<char>(flats_.size(), 0);
    for (std::size_t i = 0; i < built.bad.size(); ++i) {
      if (built.bad[i] != 0 && i >= flatCount) {
        const Index p = roundPlaces[i - flatCount];
        if (plain_[p] == 0) {
            plain_[p] = 1; // Its outline can cross itself where it is nearly
                        // parallel to its neighbor.
        } else if (!Halve(p)) {
            dropped_[p] = 1;
            out_.failed[coverOfPlace_[p]] = 1;
        }
        anyRound = true;
      } else if (built.bad[i] != 0) {
        badFlats[flatBefore[i]] = 1;
        anyFlat = true;
      }
    }
    return std::nullopt;
}

/// The solid of a mesh whose points are only right up to `rounding`
Result<CoveredSolid> SolidWith(double rounding, const Triangles& in,
                               const std::vector<int>& of,
                               const std::vector<MeshCover>& covers,
                               const CoverSpec& spec,
                               const std::atomic<bool>* stop) {
    return SolidCovering(rounding, in, of, covers, spec, stop).Run();
}

/// The heights of a face that MakeFreeSurface made. They follow exactly from
/// the spline and its derivatives at the knots.
std::optional<HeightSurface>
HeightsOf(const occ::handle<Geom_BSplineSurface> &spline) {
  if (spline->UDegree() != 3 || spline->VDegree() != 3 ||
      spline->IsURational() || spline->IsVRational() ||
      spline->NbUKnots() < 3 || spline->NbVKnots() < 3) {
    return std::nullopt;
  }
  HeightSurface out;
  out.piecesX = spline->NbUKnots() - 1;
  out.piecesY = spline->NbVKnots() - 1;
  out.fromX = spline->UKnot(1);
  out.fromY = spline->VKnot(1);
  out.stepX = (spline->UKnot(out.piecesX + 1) - out.fromX) / out.piecesX;
  out.stepY = (spline->VKnot(out.piecesY + 1) - out.fromY) / out.piecesY;
  const auto at = [&](int i, int j) {
    return std::pair{out.fromX + i * out.stepX, out.fromY + j * out.stepY};
  };
  for (int i = 0; i <= out.piecesX;
       ++i) { // Each knot at an even step, and only once
    if (std::abs(spline->UKnot(i + 1) - at(i, 0).first) > 1.0e-7 * out.stepX ||
        (i > 0 && i < out.piecesX && spline->UMultiplicity(i + 1) != 1)) {
      return std::nullopt;
    }
  }
  for (int j = 0; j <= out.piecesY; ++j) {
    if (std::abs(spline->VKnot(j + 1) - at(0, j).second) > 1.0e-7 * out.stepY ||
        (j > 0 && j < out.piecesY && spline->VMultiplicity(j + 1) != 1)) {
      return std::nullopt;
    }
  }
  // Only the height bends, so all second derivatives point up.
  gp_Pnt p;
  gp_Vec alongU, alongV, up;
  spline->D1(out.fromX, out.fromY, p, alongU, alongV);
  const gp_Vec square = alongU.Crossed(alongV);
  for (int i = 0; i <= out.piecesX; ++i) {
    for (int j = 0; j <= out.piecesY; ++j) {
      const auto [u, v] = at(i, j);
      for (const auto &bend :
           {spline->DN(u, v, 2, 0) * (out.stepX * out.stepX),
            spline->DN(u, v, 0, 2) * (out.stepY * out.stepY),
            spline->DN(u, v, 1, 1) * (out.stepX * out.stepY)}) {
        up = bend.SquareMagnitude() > up.SquareMagnitude() ? bend : up;
      }
    }
  }
  if (up.Magnitude() < 1.0e-9 * (out.stepX + out.stepY)) {
    up = square; // Flat. That can only be a level one, or X and Y would not
                 // have the right lengths.
  }
  up = (up.Dot(square) < 0.0 ? -up : up).Normalized();
  const gp_Vec x = alongU - up * alongU.Dot(up),
               y = alongV - up * alongV.Dot(up);
  constexpr double kSkew = 1.0e-6;
  if (std::abs(x.Magnitude() - 1.0) > kSkew ||
      std::abs(y.Magnitude() - 1.0) > kSkew ||
      up.Crossed(x).Dot(y) < 1.0 - kSkew) {
    return std::nullopt; // Not such a face, or it was scaled.
  }
  const gp_Pnt origin = p.Translated(x * -out.fromX + y * -out.fromY);
  out.place = {{origin.X(), origin.Y(), origin.Z()},
               {up.X(), up.Y(), up.Z()},
               {x.X(), x.Y(), x.Z()}};
  // The control value beside or at a knot, from the value there and its first
  // two derivatives
  using Weights = std::array<double, 3>;
  const auto weightsFor = [](int index, int pieces, double step) {
    const int knot = std::clamp(index - 1, 0, pieces);
    const Weights weights =
        index - 1 == knot
            ? Weights{1.0, 0.0, -step * step / 6.0}
            : Weights{1.0, index - 1 < knot ? -step : step, step * step / 3.0};
    return std::pair{knot, weights};
  };
  for (int i = 0; i < out.piecesX + 3; ++i) {
    const auto [knotX, partsX] = weightsFor(i, out.piecesX, out.stepX);
    for (int j = 0; j < out.piecesY + 3; ++j) {
      const auto [knotY, partsY] = weightsFor(j, out.piecesY, out.stepY);
      const auto [u, v] = at(knotX, knotY);
      double height = 0.0;
      for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
          const double weight = partsX[static_cast<std::size_t>(a)] *
                                partsY[static_cast<std::size_t>(b)];
          const gp_Vec part = a + b == 0 ? gp_Vec(origin, spline->Value(u, v))
                                         : spline->DN(u, v, a, b);
          height += weight * part.Dot(up);
        }
      }
      out.heights.push_back(height);
    }
  }
  return out;
}

} // namespace

std::optional<MeshCover> CoverOf(const Shape &shape) {
  const TopExp_Explorer faces(UnwrapShape(shape), TopAbs_FACE);
  if (!faces.More()) {
    return std::nullopt;
  }
  const BRepAdaptor_Surface surface(TopoDS::Face(faces.Current()));
  MeshCover out;
  switch (surface.GetType()) {
  case GeomAbs_Plane:
    out.place = PlaceOf(surface.Plane().Position());
    return out;
  case GeomAbs_Cylinder:
    out.kind = MeshCover::Kind::Cylinder;
    out.place = PlaceOf(surface.Cylinder().Position());
    out.radius = surface.Cylinder().Radius();
    return out;
  case GeomAbs_Cone: {
    gp_Ax3 place = surface.Cone().Position();
    if (surface.Cone().SemiAngle() < 0.0) {
      place = gp_Ax3(place.Location(), place.Direction().Reversed(),
                     place.XDirection());
    }
    out.kind = MeshCover::Kind::Cone;
    out.place = PlaceOf(place);
    out.radius = surface.Cone().RefRadius();
    out.halfAngle = std::abs(surface.Cone().SemiAngle());
    return out;
  }
  case GeomAbs_Sphere:
    out.kind = MeshCover::Kind::Ball;
    out.place = PlaceOf(surface.Sphere().Position());
    out.radius = surface.Sphere().Radius();
    return out;
  case GeomAbs_Torus:
    out.kind = MeshCover::Kind::Ring;
    out.place = PlaceOf(surface.Torus().Position());
    out.radius = surface.Torus().MajorRadius();
    out.tubeRadius = surface.Torus().MinorRadius();
    return out;
  case GeomAbs_BSplineSurface:
    if (auto heights = HeightsOf(surface.BSpline())) {
      out.kind = MeshCover::Kind::Heights;
      out.heights = std::move(*heights);
      return out;
    }
    return std::nullopt;
  default:
    return std::nullopt;
  }
}

namespace {

/// The surfaces beside each point of a mesh
std::vector<std::vector<int>> CoversAtPoints(const Triangles &mesh,
                                             const std::vector<int> &of) {
  std::vector<std::vector<int>> around(mesh.points.size());
  for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
    if (of[t] < 0) {
      continue;
    }
    for (const auto p : mesh.corners[t]) {
      if (auto &list = around[p];
          std::find(list.begin(), list.end(), of[t]) == list.end()) {
        list.push_back(of[t]);
      }
    }
  }
  return around;
}

} // namespace

std::vector<int> WithoutMisfits(const Triangles &mesh, std::vector<int> of,
                                const std::vector<MeshCover> &covers,
                                double tolerance) {
  std::vector<RoundSurface> surfaces;
  for (const auto &cover : covers) {
    surfaces.push_back(SurfaceOf(cover));
  }
  const auto at = [&mesh](std::uint32_t i) {
    return gp_Pnt(mesh.points[i].x, mesh.points[i].y, mesh.points[i].z);
  };
  // How much of a triangle faces the same way as its surface
  const auto facingOf = [&](std::size_t t) {
    const auto &[a, b, c] = mesh.corners[t];
    const gp_Vec area = gp_Vec(at(a), at(b)).Crossed(gp_Vec(at(a), at(c)));
    const gp_Pnt middle((at(a).XYZ() + at(b).XYZ() + at(c).XYZ()) / 3.0);
    return std::pair{
        area.Dot(
            surfaces[static_cast<std::size_t>(of[t])].Nearest(middle).second),
        area.Magnitude()};
  };
  std::vector<double> facing(covers.size(), 0.0);
  for (std::size_t t = 0; t < of.size(); ++t) {
    if (of[t] >= 0) {
      facing[static_cast<std::size_t>(of[t])] += facingOf(t).first;
    }
  }
  constexpr double kLeastFacing = 0.2;
  constexpr int kPlaces =
      16; // A surface can swing between the corners of a long triangle.
  for (std::size_t t = 0; t < of.size(); ++t) {
    if (of[t] < 0) {
      continue;
    }
    const auto cover = static_cast<std::size_t>(of[t]);
    const auto [ahead, whole] = facingOf(t);
    bool fits = (facing[cover] < 0.0 ? -ahead : ahead) > kLeastFacing * whole;
    for (std::size_t side = 0; side < 3 && fits; ++side) {
      const gp_XYZ a = at(mesh.corners[t][side]).XYZ(),
                   b = at(mesh.corners[t][(side + 1) % 3]).XYZ();
      for (int i = 0; i < kPlaces && fits; ++i) {
        fits = std::abs(surfaces[cover].Distance(
                   gp_Pnt(a + (b - a) * (static_cast<double>(i) / kPlaces)))) <=
               tolerance;
      }
    }
    of[t] = fits ? of[t] : -1;
  }
  return of;
}

Triangles MovedOnto(const Triangles &mesh, const std::vector<int> &of,
                    const std::vector<MeshCover> &covers,
                    const MoveSpec &spec) {
  std::vector<RoundSurface> surfaces;
  for (const auto &cover : covers) {
    surfaces.push_back(SurfaceOf(cover));
  }
  const auto around = CoversAtPoints(mesh, of);
  Triangles out = mesh;
  for (std::size_t i = 0; i < around.size(); ++i) {
    if (around[i].empty()) {
      continue;
    }
    std::vector<const RoundSurface *> beside;
    for (const int c : around[i]) {
      beside.push_back(&surfaces[static_cast<std::size_t>(c)]);
    }
    const gp_Pnt start(mesh.points[i].x, mesh.points[i].y, mesh.points[i].z);
    const bool hasChanged =
        std::any_of(beside.begin(), beside.end(), [&](const auto *s) {
          return std::abs(s->Distance(start)) > spec.tolerance;
        });
    if (!hasChanged && !spec.all) {
      continue;
    }
    gp_Pnt place = MeetingOf(beside, start);
    if (hasChanged &&
        std::any_of(beside.begin(), beside.end(), [&](const auto *s) {
          return std::abs(s->Distance(place)) > 0.1 * spec.tolerance;
        })) {
      // They don't meet any more, such as a hole and the rounded edge that ran
      // into it. The one that changed counts.
      std::erase_if(beside, [&](const auto *s) {
        return std::abs(s->Distance(start)) <= spec.tolerance;
      });
      place = MeetingOf(beside, start);
    }
    if (!hasChanged && place.Distance(start) > 2.0 * spec.tolerance) {
      continue; // They nearly touch, and meet somewhere else.
    }
    out.points[i] = {place.X(), place.Y(), place.Z()};
  }
  return out;
}

namespace {

/// Triangles too narrow for a face go away when points join that are a little
/// farther apart.
constexpr std::array<double, 3> kRoundings{1.0, 8.0, 64.0};

} // namespace

std::string WhyNotClosed(const Triangles &mesh) {
  if (!HasValidCorners(mesh)) {
    return "The mesh is damaged";
  }
  std::string first;
  for (const double wider : kRoundings) {
    ClosedMesh closed;
    ClosedGaps gaps;
    auto reason = JoinIntoClosedMesh(mesh, wider * RoundingOf(mesh.points),
                                     &gaps, closed);
    if (reason.empty()) {
      return {};
    }
    first = first.empty() ? std::move(reason) : first;
  }
  return first;
}

Result<CoveredSolid> SolidOnMesh(const Triangles &in,
                                 const std::vector<int> &of,
                                 const std::vector<MeshCover> &covers,
                                 const CoverSpec &spec,
                                 const std::atomic<bool> *stop) {
  using Out = Result<CoveredSolid>;
  if (!HasValidCorners(in) || of.size() != in.corners.size() ||
      std::any_of(of.begin(), of.end(), [&](int c) {
        return c >= static_cast<int>(covers.size());
      })) {
    return Out::Failure("The surfaces do not belong to this mesh");
  }
  return Guarded("The mesh could not be turned into a solid", [&]() {
    const double rounding = RoundingOf(in.points);
    auto first = Out::Failure({});
    for (const double wider : kRoundings) {
      auto next = SolidWith(wider * rounding, in, of, covers, spec, stop);
      if (next || (stop && *stop)) {
        return next;
      }
      if (first.error.empty()) {
        first = std::move(next);
      }
    }
    return first;
  });
}

} // namespace spark3d::kernel
