#pragma once

#include "cage_symmetry.hpp"

namespace spark3d::freeform {

// The changes that put points of a cage where something else says. The selection is already checked,
// and `mirror` is null without one.

/// Puts points at their new places. Frozen ones stay, and it fails when all of them are.
[[nodiscard]] kernel::Result<Cage> Moved(Cage cage, const Moves& moves);

[[nodiscard]] kernel::Result<Cage> Slide(const Cage& cage, const CageEdit& edit, const Mirror* mirror);
[[nodiscard]] kernel::Result<Cage> Flatten(const Cage& cage, const CageEdit& edit, const Mirror* mirror);
[[nodiscard]] kernel::Result<Cage> Straighten(const Cage& cage, const CageEdit& edit, const Mirror* mirror);
[[nodiscard]] kernel::Result<Cage> PullTo(const Cage& cage, const CageEdit& edit, const Mirror* mirror);
[[nodiscard]] kernel::Result<Cage> Match(const Cage& cage, const CageEdit& edit, const Mirror* mirror);

/// Four faces in the place of each of these, while the surface stays where it was.
[[nodiscard]] Cage RefineFaces(const Cage& cage, const std::set<int>& faces);

} // namespace spark3d::freeform
