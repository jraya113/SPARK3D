#pragma once

#include "spark3d/meshedit/mesh_edit.hpp"

#include <cstddef>

namespace spark3d::meshedit {

/// What repeats inside of a body. Saved documents store the number, so append new ones.
enum class LatticeCell {
    Gyroid,      // One smooth wall that divides the space in two
    SchwarzP,    // A smooth wall with round openings to all six sides
    SchwarzD,    // A smooth wall that crosses like the bonds of a diamond
    Cross,       // Rods along the three directions
    XCell,       // Rods from corner to corner through the middle
    Octet,       // Rods in triangles, the stiffest one for its weight
    DiamondWall, // Upright walls that cross as an X
    Honeycomb,   // Upright walls around hexagons
};
inline constexpr int kLatticeCells = 8;

/// How the share of material changes through the body.
enum class LatticeSpread {
    Even,
    Along,     // From one end of the body to the other
    NearFaces, // From some faces inwards
};

struct Lattice {
    LatticeCell cell = LatticeCell::Gyroid;
    Vec3 size{10.0, 10.0, 10.0};
    Vec3 shift{};          // Moves the cells
    Vec3 turnDeg{};        // Turns them around x, then y, then z
    double solidity = 0.3; // Share of the space that is material
    LatticeSpread spread = LatticeSpread::Even;
    double endSolidity = 0.5; // At the far end, or at the faces
    Vec3 direction{0.0, 0.0, 1.0};
    double blend = 10.0; // The distance from the faces to where `solidity` starts
    double skin = 0.0;   // A closed wall inside of the surface
    double detail = 0.5; // From 0 for coarse to 1 for fine. Below 0 it is a draft for a preview, which may not be closed
};

/// The faces that some settings look at. Without triangles, they mean the whole surface.
struct LatticeFaces {
    Triangles nearby;    // Of LatticeSpread::NearFaces
    Triangles covered; // Those that get the skin
};

/// About how thick the walls or rods get in mm, where the share of material is `solidity`.
[[nodiscard]] double ThicknessOf(const Lattice& lattice, double solidity);

/// Fills a closed mesh with a lattice instead of solid material. The outside keeps its shape exactly.
[[nodiscard]] Result<Triangles> FillWithLattice(const Triangles& mesh, const Lattice& lattice, const LatticeFaces& faces = {});

} // namespace spark3d::meshedit
