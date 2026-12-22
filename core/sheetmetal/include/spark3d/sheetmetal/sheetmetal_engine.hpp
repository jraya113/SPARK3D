#pragma once

#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::sheetmetal {

/// Headless Sheet Metal workbench engine (zero Qt dependencies):
/// - Base Face, Edge Flange, Hem, and Bend Relief modeling via OCCT
/// - Analytical K-factor bend allowance / outside setback / bend deduction
/// - Flat Pattern unfolding with bend lines and structured bend tables
/// - 1:1 DXF flat-pattern export (OUTLINE, BEND_UP, BEND_DOWN layers) and
///   optional out-of-process libdxfrw CLI helper invocation for GPLv2 isolation.
class SheetMetalEngine {
public:
    // --- Analytical Bend Math ---
    /// BA = (angleRad) * (R + K * T)
    [[nodiscard]] static double ComputeBendAllowance(
        double bendRadiusMm,
        double thicknessMm,
        double bendAngleDeg,
        double kFactor) noexcept;

    /// OSSB = tan(angleRad / 2) * (R + T), or R + T for a 180 degree hem
    [[nodiscard]] static double ComputeOutsideSetback(
        double bendRadiusMm,
        double thicknessMm,
        double bendAngleDeg) noexcept;

    /// BD = 2 * OSSB - BA
    [[nodiscard]] static double ComputeBendDeduction(
        double bendRadiusMm,
        double thicknessMm,
        double bendAngleDeg,
        double kFactor) noexcept;

    // --- 3D Sheet Metal Features (OCCT B-Rep) ---
    [[nodiscard]] static kernel::Result<kernel::Shape> MakeBaseFace(
        double widthMm,
        double lengthMm,
        const SheetMetalRule& rule = {});

    [[nodiscard]] static kernel::Result<kernel::Shape> AddEdgeFlange(
        double baseWidthMm,
        double baseLengthMm,
        const FlangeSpec& flange,
        const SheetMetalRule& rule = {});

    [[nodiscard]] static kernel::Result<kernel::Shape> AddHem(
        double baseWidthMm,
        double baseLengthMm,
        double hemLengthMm,
        double hemGapMm,
        const SheetMetalRule& rule = {});

    [[nodiscard]] static kernel::Result<kernel::Shape> ApplyBendRelief(
        const kernel::Shape& sheetShape,
        double xMm,
        double yMm,
        double widthMm,
        double depthMm,
        double thicknessMm,
        bool roundRelief = false);

    // --- Flat Pattern Unfolding ---
    /// Unfolds a base sheet plus sequential edge flanges/hems into a 1:1 2D flat pattern
    /// with bend lines and a bend table. Developed length equals:
    ///   sum(flat segments) + sum(BA)  (equivalently, sum(outside legs) - sum(BD)).
    [[nodiscard]] static kernel::Result<FlatPattern2D> UnfoldFlatPattern(
        double baseWidthMm,
        double baseLengthMm,
        const std::vector<FlangeSpec>& flanges,
        const SheetMetalRule& rule = {});

    // --- 1:1 DXF Export ---
    /// Exports a 1:1 flat pattern DXF with OUTLINE, BEND_UP, and BEND_DOWN layers.
    [[nodiscard]] static kernel::Result<bool> ExportFlatPatternDxf(
        const FlatPattern2D& pattern,
        const std::filesystem::path& outputPath);

    /// Runs an out-of-process GPLv2 libdxfrw CLI helper (e.g. `dwg2dxf` / `dxf_helper`)
    /// to convert/normalize the generated flat-pattern DXF without linking GPLv2 into /core.
    [[nodiscard]] static kernel::Result<bool> ExportFlatPatternDxfViaHelper(
        const FlatPattern2D& pattern,
        const std::filesystem::path& outputPath,
        const std::filesystem::path& libdxfrwHelperExe);
};

} // namespace spark3d::sheetmetal
