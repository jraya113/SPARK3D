#pragma once

#include "spark3d/bim/spark3d_engine_bridges.hpp"

#include <filesystem>
#include <memory>

namespace spark3d::bim_engines {

/// Reads plans from DXF and DWG files, and writes sheets as PDF.
/// `dwgConverter`: the program spark3d-dwg. Empty looks for it on PATH.
[[nodiscard]] std::unique_ptr<bim::ICadInteropBridge> MakeCadBridge(std::filesystem::path dwgConverter = {});

/// Exact walls with openings, and sketches with constraints.
///
/// A constraint is a word and the numbers of its points, which count from 0:
/// "fixed 0", "horizontal 0 1", "vertical 0 1", "distance 0 1 5.5", "parallel 0 1 2 3",
/// "perpendicular 0 1 2 3", "equal 0 1 2 3" and "angle 0 1 2 3 30".
[[nodiscard]] std::unique_ptr<bim::IBrepSketchBridge> MakeBrepBridge();

/// Stress in the structure of a building. Nothing where SPARK3D has no solver, as on a tablet.
[[nodiscard]] std::unique_ptr<bim::IFeaSolverBridge> MakeFeaBridge();

} // namespace spark3d::bim_engines
