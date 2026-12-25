#pragma once

#include "spark3d/kernel/free_surface.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <atomic>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::kernel {

/// An endless surface that takes the place of some triangles of a mesh.
struct MeshCover {
  enum class Kind { Plane, Cylinder, Cone, Ball, Ring, Heights };
  Kind kind = Kind::Plane;
  Plane3 place; // The normal is the axis. The middle of a ball or ring, a place
                // on a plane or an axis
  double radius =
      0.0; // Of a cone, at `place`. Of a ring, to the middle of its tube
  double tubeRadius = 0.0; // Only of a ring
  double halfAngle =
      0.0; // Only of a cone, in radians. It gets wider along the axis
  HeightSurface heights{}; // Only of a height surface, which has its own place
};

/// The surface of a face, without its borders. Nothing for a surface that is
/// neither flat nor round nor from MakeFreeSurface.
[[nodiscard]] std::optional<MeshCover> CoverOf(const Shape &face);

/// Takes away the triangles that are farther than `tolerance` from their
/// surface, or fold over seen from it, because they would spoil the outline of
/// its face. They get -1.
[[nodiscard]] std::vector<int>
WithoutMisfits(const Triangles &mesh, std::vector<int> of,
               const std::vector<MeshCover> &covers, double tolerance);

/// Moves points of the mesh to where the surfaces beside them meet.
struct MoveSpec {
  double tolerance = 0.0; // Points farther than this from a surface beside them
                          // move, because the surface has changed.
  bool all = false; // So do the others, by up to twice as much. It takes the
                    // errors of a scan away.
};
[[nodiscard]] Triangles MovedOnto(const Triangles &mesh,
                                  const std::vector<int> &of,
                                  const std::vector<MeshCover> &covers,
                                  const MoveSpec &spec);

struct CoverSpec {
  double tolerance = 0.0; // How far the mesh may be from the surfaces, in mm
  std::size_t maxFaces = kMaxFacesOfMeshSolid;
  bool dropBad = true; // Triangles stand in for a surface whose face does not
                       // work. Otherwise, there is no solid then
};

struct CoveredSolid {
  Shape shape; // Null when some faces did not work and `dropBad` was not set
  std::vector<char> failed{}; // By cover: its face did not work
  std::size_t facets = 0;     // How many flat faces stand in for triangles
  std::vector<int>
      of{}; // By triangle: the surface of its face in the solid, or -1
  std::vector<int>
      faceCovers{}; // By face of the shape: its surface, or -1 for a facet
};

/// Why the mesh can't enclose a solid, such as edges where more than two
/// triangles meet, or nothing. Small gaps are no problem.
[[nodiscard]] std::string WhyNotClosed(const Triangles &mesh);

/// The solid that a closed mesh encloses. Its faces lie on `covers` where `of`
/// names one for a triangle, and are flat facets where it is -1. They meet
/// where their surfaces cross near the mesh, so the solid is always closed.
[[nodiscard]] Result<CoveredSolid>
SolidOnMesh(const Triangles &mesh, const std::vector<int> &of,
            const std::vector<MeshCover> &covers, const CoverSpec &spec,
            const std::atomic<bool> *stop = nullptr);

} // namespace spark3d::kernel
