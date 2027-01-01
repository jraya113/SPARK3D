#pragma once

#include "face_graph.hpp"

#include <set>

namespace spark3d::recognition {

/// The solid without these faces. Flat faces that had a hole where they were are whole again. Null
/// when that leaves it open, so that other faces would have to grow.
[[nodiscard]] TopoDS_Shape ClosedWithout(const FaceGraph& graph, const std::set<int>& faces);

} // namespace spark3d::recognition
