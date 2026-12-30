#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <span>
#include <vector>

namespace spark3d::kernel {

// Rules that find the faces, edges and bodies that belong with a selected one. Faces and edges are
// given by their index in the body, as in FaceInfo and EdgeInfo. The results are in rising order and
// hold the item itself. They are empty when it does not exist.

/// The edges that go on from this one without a corner.
[[nodiscard]] std::vector<int> TangentEdges(const Shape& body, int edge);
/// The edges of each boundary that this edge is part of: usually one on either side of it.
[[nodiscard]] std::vector<std::vector<int>> EdgeLoops(const Shape& body, int edge);
/// What an edge can be extended to, step by step: itself with the edges that go on without a corner, then each
/// of its loops. Leaves out what a step before already was.
[[nodiscard]] std::vector<std::vector<int>> EdgeChains(const Shape& body, int edge);
/// The round edges with the same radius, or the other edges with the same length.
[[nodiscard]] std::vector<int> SameSizeEdges(const Shape& body, int edge);

/// How the two faces at each edge of a body meet, by the index of the edge.
enum class EdgeBend {
    None, // They go on without a corner, or the edge has only one face
    Inward,
    Outward,
};
[[nodiscard]] std::vector<EdgeBend> EdgeBends(const Shape& body);

/// The faces that go on from this one without a corner.
[[nodiscard]] std::vector<int> TangentFaces(const Shape& body, int face);
[[nodiscard]] std::vector<int> NeighborFaces(const Shape& body, int face);
/// All faces of the pocket or hole that this face belongs to: those that can be reached over
/// corners that point into the body, and over smooth edges.
[[nodiscard]] std::vector<int> PocketFaces(const Shape& body, int face);
/// Everything around `face` up to the faces in `boundary`, which are part of the result.
[[nodiscard]] std::vector<int> RegionFaces(const Shape& body, int face, std::span<const int> boundary);
/// The round faces with the same radius that bend the same way, or the other faces with the same area.
[[nodiscard]] std::vector<int> SameSizeFaces(const Shape& body, int face);

/// True when the bodies have the same shape and size, wherever they lie. A mirror image counts as
/// the same.
[[nodiscard]] bool IsSameShape(const Shape& a, const Shape& b);
/// True when the volumes differ by less than one in a thousand.
[[nodiscard]] bool IsSameVolume(const Shape& a, const Shape& b);

} // namespace spark3d::kernel
