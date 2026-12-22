#pragma once

#include "spark3d/io/io_types.hpp"

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::io {

/// Headless import/export pipeline for SPARK3D. Zero Qt dependencies.
/// - 3D B-Rep & Assemblies: STEP (AP203/214/242 w/ XCAF names, colors, PMI), IGES, BREP.
/// - 3D Meshes: STL, OBJ, PLY, glTF 2.0 / GLB, 3MF (lib3mf).
/// - 2D Drawings: OCCT HLRBRep_Algo projection, SVG export/import, 2D PDF (libHaru),
///   DXF export/import + out-of-process libdxfrw CLI helper for DWG->DXF GPLv2 isolation.
/// - 3D PDF: export-only via libHaru + ECMA-363 U3D stream.
class IoPipeline {
public:
    // --- 3D B-Rep & Assemblies (Open CASCADE + XCAF) ---
    [[nodiscard]] static kernel::Result<bool> ExportStep(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        StepSchema schema = StepSchema::AP242);
    [[nodiscard]] static kernel::Result<AssemblyDocument> ImportStep(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportIges(
        const AssemblyDocument& doc,
        const std::filesystem::path& path);
    [[nodiscard]] static kernel::Result<AssemblyDocument> ImportIges(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportBrep(
        const kernel::Shape& shape,
        const std::filesystem::path& path);
    [[nodiscard]] static kernel::Result<kernel::Shape> ImportBrep(
        const std::filesystem::path& path);

    // --- Tessellation helper ---
    [[nodiscard]] static kernel::Result<TriangleMesh> TessellateShape(
        const kernel::Shape& shape,
        double linearDeflection = 0.1,
        double angularDeflection = 0.35);
    [[nodiscard]] static kernel::Result<kernel::Shape> MeshToShape(const TriangleMesh& mesh);
    [[nodiscard]] static kernel::BoundingBox ComputeMeshBounds(const TriangleMesh& mesh);
    [[nodiscard]] static double ComputeMeshVolume(const TriangleMesh& mesh);

    // --- 3D Meshes ---
    [[nodiscard]] static kernel::Result<bool> ExportStl(
        const kernel::Shape& shape,
        const std::filesystem::path& path,
        bool binary = true,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<kernel::Shape> ImportStl(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportObj(
        const kernel::Shape& shape,
        const std::filesystem::path& path,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportObj(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportPly(
        const kernel::Shape& shape,
        const std::filesystem::path& path,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportPly(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportGltf(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportGltf(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> Export3mf(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<TriangleMesh> Import3mf(
        const std::filesystem::path& path);

    // --- 2D Drawings (HLRBRep_Algo + SVG / 2D PDF / DXF / DWG CLI helper) ---
    [[nodiscard]] static kernel::Result<Drawing2D> ProjectOrthographic(
        const kernel::Shape& shape,
        OrthoView view,
        int edgeSamples = 24);

    // --- v0.5.0 Multi-Sheet Associative Drawings ---
    [[nodiscard]] static kernel::Result<Drawing2D> ProjectSectionView(
        const kernel::Shape& shape,
        const kernel::Plane3& sectionPlane,
        int edgeSamples = 24);

    [[nodiscard]] static kernel::Result<Drawing2D> ProjectDetailView(
        const Drawing2D& parentView,
        const kernel::Vec2& center,
        double radius,
        double magnification = 2.0);

    [[nodiscard]] static std::vector<Centerline2D> BuildCenterlines(
        const Drawing2D& view);

    /// Re-projects every view in `doc` from `updatedModel` and updates all
    /// associative centerlines and linear/radial/angular dimensions.
    [[nodiscard]] static kernel::Result<bool> UpdateDrawingDocument(
        DrawingDocument& doc,
        const kernel::Shape& updatedModel,
        int edgeSamples = 24);

    [[nodiscard]] static kernel::Result<bool> ExportMultiSheetPdf2D(
        const DrawingDocument& doc,
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingSheetSvg(
        const DrawingSheet& sheet,
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingSheetDxf(
        const DrawingSheet& sheet,
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingSvg(
        const Drawing2D& drawing,
        const std::filesystem::path& path,
        const std::string& title = "SPARK3D Drawing");
    [[nodiscard]] static kernel::Result<Sketch2DData> ImportSvg(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingPdf2D(
        const Drawing2D& drawing,
        const std::filesystem::path& path,
        const std::string& title = "SPARK3D Drawing");

    [[nodiscard]] static kernel::Result<bool> ExportDrawingDxf(
        const Drawing2D& drawing,
        const std::filesystem::path& path);
    [[nodiscard]] static kernel::Result<Sketch2DData> ImportDxf(
        const std::filesystem::path& path);

    /// Invokes the standalone GPLv2 libdxfrw `dwg2dxf` CLI helper out-of-process
    /// to convert a DWG file into DXF (isolating GPLv2 from /core). The helper can run forever
    /// on a damaged file, so it is stopped at the time limit.
    [[nodiscard]] static kernel::Result<bool> ConvertDwgToDxfOutOfProcess(
        const std::filesystem::path& dwgPath,
        const std::filesystem::path& dxfOutputPath,
        const std::filesystem::path& dwg2dxfExe = {},
        std::chrono::milliseconds timeLimit = std::chrono::minutes(2));

    // --- 3D PDF (export-only via libHaru + ECMA-363 U3D) ---
    [[nodiscard]] static kernel::Result<bool> Export3dPdf(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        const std::string& title = "SPARK3D 3D Assembly",
        double linearDeflection = 0.1);
};

} // namespace spark3d::io
