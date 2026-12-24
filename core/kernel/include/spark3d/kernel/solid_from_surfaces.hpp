#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <atomic>
#include <functional>
#include <vector>

namespace spark3d::kernel {

struct JoinSpec {
    double extend = 0.0;    // Flat and round pieces grow by this on every side, in mm, so that they cross
    double tolerance = 0.0; // Pieces that are closer than this to one common surface become one
};

/// The solid that surfaces enclose, such as those that were fitted to a scan.
struct Joined {
    Shape shape;
    double volume = 0.0;
    double doubtful = 0.0; // The volume that may be on the wrong side, because no surface divides it
    double covered = 0.0;  // How much of the part lies in any closed space. The rest is not closed off
};

/// Surfaces that cross divide the space into closed ones. `shareInside` says how much of such a space belongs to
/// the part, from 0 to 1, and the solid is made of those with more than half.
[[nodiscard]] Result<Joined> JoinSurfaces(const std::vector<Shape>& surfaces, const JoinSpec& spec,
                                          const std::function<double(const Shape&)>& shareInside,
                                          const std::atomic<bool>* stop = nullptr);

/// A piece of a cylinder or a ring that runs smoothly into two other surfaces, and only rounds the edge
/// between them. Or a piece of a ball where such edges meet, which has no edge of its own.
struct Rounding {
    int surface = -1;             // The places in the list
    int first = -1, second = -1;  // -1 for a ball
    double radius = 0.0;
};

/// Each entry of `surfaces` is one face that ends where the rounding ends. `tolerance` is how far the surfaces
/// may miss each other, in mm.
[[nodiscard]] Result<std::vector<Rounding>> FindRoundings(const std::vector<Shape>& surfaces, double tolerance);

/// The edges of `solid` that the rounding belongs to. They lie between its two surfaces and beside it.
[[nodiscard]] Result<std::vector<int>> EdgesOfRounding(const Shape& solid, const std::vector<Shape>& surfaces,
                                                       const Rounding& rounding, double tolerance);

} // namespace spark3d::kernel
