#pragma once

#include "spark3d/freeform/cage_edit.hpp"

namespace spark3d::freeform {

// The changes that join parts of a cage, or close it. The selection is already checked. `across`
// holds the matching parts on the other side of a mirror, or nothing.

[[nodiscard]] kernel::Result<Cage> Bridge(const Cage& cage, const CageEdit& edit, const CageSelection& across);
[[nodiscard]] kernel::Result<Cage> Fill(const Cage& cage, const CageEdit& edit, const CageSelection& across);
[[nodiscard]] kernel::Result<Cage> Weld(const Cage& cage, const CageEdit& edit, const CageSelection& across);
[[nodiscard]] kernel::Result<Cage> Collapse(const Cage& cage, const CageEdit& edit, const CageSelection& across);

/// Leaves out points without a face, and creases without an edge.
void Tidy(Cage& cage);

} // namespace spark3d::freeform
