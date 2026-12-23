#pragma once

#include "spark3d/sheetmetal/sheet_motion.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <filesystem>
#include <vector>

namespace spark3d::sheetmetal {

/// Headless sheet metal operations. They read a sheet from the faces of a solid, not from the way
/// it was made, so they also work after holes, cutouts and other features, and on imported parts.
class SheetMetalEngine {
public:
    // --- Bend math ---
    /// Length of the neutral line of a bend: angle * (R + K * T)
    [[nodiscard]] static double ComputeBendAllowance(
        double bendRadiusMm, double thicknessMm, double bendAngleDeg, double kFactor) noexcept;

    /// From the start of the bend to where the outer faces would meet: tan(angle / 2) * (R + T).
    /// For 180 degrees and more, to the outermost point of the fold: R + T.
    [[nodiscard]] static double ComputeOutsideSetback(
        double bendRadiusMm, double thicknessMm, double bendAngleDeg) noexcept;

    /// 2 * setback - allowance
    [[nodiscard]] static double ComputeBendDeduction(
        double bendRadiusMm, double thicknessMm, double bendAngleDeg, double kFactor) noexcept;

    // --- Folding ---
    /// The step for a flange that is `lengthMm` long, measured along the wall as `from` says.
    [[nodiscard]] static kernel::Result<FoldStep> FlangeStep(
        double lengthMm, double angleDeg, double bendRadiusMm, double thicknessMm,
        HeightFrom from = HeightFrom::OuterFaces);

    /// The steps for a hem. `lengthMm` is measured from the outermost point of the fold, `gapMm` is
    /// the space inside it. Teardrop and Rolled use `radiusMm`, and Rolled also `angleDeg`.
    [[nodiscard]] static kernel::Result<std::vector<FoldStep>> HemSteps(
        HemKind kind, double lengthMm, double gapMm, double radiusMm, double angleDeg, double thicknessMm);

    /// How thick the sheet is at one of its straight edges.
    [[nodiscard]] static kernel::Result<double> MeasureThickness(const kernel::Shape& sheet, int edge);

    /// Where the fold at the first edge of `spec` goes.
    [[nodiscard]] static kernel::Result<FoldPath> PathOfFold(const kernel::Shape& sheet, const EdgeFoldSpec& spec);

    /// Adds the same flange or hem to one or more edges of a sheet.
    [[nodiscard]] static kernel::Result<EdgeFold> FoldAtEdges(
        const kernel::Shape& sheet, const EdgeFoldSpec& spec, const SheetMetalRule& rule);

    /// A sheet with the shape of an open section of lines and arcs.
    [[nodiscard]] static kernel::Result<kernel::Shape> MakeContourFlange(
        const std::vector<kernel::ProfileCurve>& section, const kernel::Plane3& plane, const ContourSpec& spec);

    /// A sheet with the shape of an open section that is turned around an axis.
    [[nodiscard]] static kernel::Result<kernel::Shape> MakeContourRoll(
        const std::vector<kernel::ProfileCurve>& section, const kernel::Plane3& plane, const RollFlangeSpec& spec);

    /// A transition between two closed sections, made of flat pieces with bends between them.
    [[nodiscard]] static kernel::Result<kernel::Shape> MakeLoftedFlange(
        const std::vector<kernel::ProfileCurve>& first, const kernel::Plane3& firstPlane,
        const std::vector<kernel::ProfileCurve>& second, const kernel::Plane3& secondPlane,
        const LoftFlangeSpec& spec);

    /// Bends a flat piece along a line. The size of the flat pattern stays the same.
    [[nodiscard]] static kernel::Result<SheetEdit> FoldAtLine(const kernel::Shape& sheet, const LineFoldSpec& spec);

    // --- Openings and corners ---
    /// What a rip cuts away: a slot through the wall behind the face.
    [[nodiscard]] static kernel::Result<kernel::Shape> RipTool(const kernel::Shape& sheet, const RipSpec& spec);

    /// The holes or dimples of a punch. `removed` is cut away before `added` is joined.
    [[nodiscard]] static kernel::Result<EdgeFold> Punch(const kernel::Shape& sheet, const PunchSpec& spec);

    /// Lengthens two walls until they meet.
    [[nodiscard]] static kernel::Result<EdgeFold> CloseCorner(const kernel::Shape& sheet, const CornerSpec& spec);

    /// Joins two edges with one or two bends. The second sheet is null when both edges are on the first.
    [[nodiscard]] static kernel::Result<SheetJoin> JoinEdges(const kernel::Shape& first, const kernel::Shape& second,
                                                             const JoinSpec& spec, const SheetMetalRule& rule);

    /// Cuts a shape out of the unfolded sheet, so that it goes across bends, and folds the sheet
    /// again. `tool` crosses the flat face `options.stationaryFace`, which stays in place.
    [[nodiscard]] static kernel::Result<SheetEdit> CutAcrossBends(
        const kernel::Shape& sheet, const kernel::Shape& tool, const UnfoldOptions& options);

    /// Turns a solid with flat faces into a folded sheet that covers it.
    [[nodiscard]] static kernel::Result<SheetEdit> ConvertSolid(const kernel::Shape& solid, const ConvertSpec& spec);

    /// The thickness of a body that is one sheet already.
    [[nodiscard]] static kernel::Result<double> SheetThickness(const kernel::Shape& sheet);

    // --- Unfolding ---
    /// Lays bends flat inside the part, so that shapes can be cut across them. `bendFaces` are round
    /// faces of the bends, and none stands for all bends. `open` has the bends that lie flat already.
    [[nodiscard]] static kernel::Result<UnfoldEdit> Unfold(const kernel::Shape& sheet, const UnfoldOptions& options,
                                                           const std::vector<int>& bendFaces,
                                                           const OpenBendsPtr& open = {});
    [[nodiscard]] static kernel::Result<SheetEdit> Refold(const kernel::Shape& sheet, const OpenBendsPtr& bends);

    [[nodiscard]] static kernel::Result<DevelopmentPtr> Develop(
        const kernel::Shape& sheet, const UnfoldOptions& options);

    [[nodiscard]] static kernel::Result<FlatPattern> MakeFlatPattern(const DevelopmentPtr& development);

    /// The part on its way to the flat sheet, for a picture that moves.
    [[nodiscard]] static kernel::Result<SheetMotion> MakeMotion(const DevelopmentPtr& development);

    // --- Export ---
    /// A 1:1 DXF with the layers OUTLINE, BEND_UP, BEND_DOWN and FORM.
    [[nodiscard]] static kernel::Result<bool> ExportFlatPatternDxf(
        const FlatPattern& pattern, const std::filesystem::path& outputPath);
};

} // namespace spark3d::sheetmetal
