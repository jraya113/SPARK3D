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
    [[nodiscard]] static kernel::BoundingBox ComputeMeshBounds(const TriangleMesh& mesh);
    [[nodiscard]] static double ComputeMeshVolume(const TriangleMesh& mesh);

    // --- 3D Meshes ---
    [[nodiscard]] static kernel::Result<bool> ExportStl(
        const kernel::Shape& shape,
        const std::filesystem::path& path,
        bool binary = true,
        double linearDeflection = 0.1);
    [[nodiscard]] static kernel::Result<bool> ExportStl(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        bool binary,
        const MeshOptions& options);
    [[nodiscard]] static kernel::Result<kernel::Shape> ImportStl(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportObj(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        const MeshOptions& options = {});
    /// All objects of the file as one mesh. See ReadMeshFile for the objects themselves.
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportObj(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportPly(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        const MeshOptions& options = {});
    /// All objects of the file as one mesh. See ReadMeshFile for the objects themselves.
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportPly(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportGltf(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        const MeshOptions& options = {});
    /// All objects of the file as one mesh. See ReadMeshFile for the objects themselves.
    [[nodiscard]] static kernel::Result<TriangleMesh> ImportGltf(
        const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> Export3mf(
        const AssemblyDocument& doc,
        const std::filesystem::path& path,
        const MeshOptions& options = {});
    /// All objects of the file as one mesh. See ReadMeshFile for the objects themselves.
    [[nodiscard]] static kernel::Result<TriangleMesh> Import3mf(
        const std::filesystem::path& path);

    // --- 2D Drawings (HLRBRep_Algo + SVG / 2D PDF / DXF / DWG CLI helper) ---
    [[nodiscard]] static kernel::Result<Drawing2D> ProjectOrthographic(
        const kernel::Shape& shape,
        OrthoView view,
        int edgeSamples = 24);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingSvg(
        const Drawing2D& drawing,
        const std::filesystem::path& path,
        const std::string& title = "Spark Designer Drawing");
    /// Lines, shapes and paths. As in the file, the second coordinate points down.
    [[nodiscard]] static kernel::Result<Sketch2DData> ImportSvg(
        const std::filesystem::path& path);
    /// The lines and curves that a program drew on a page, which counts from 1. Text and pictures are left out,
    /// and so are the lines of a scanned page, which is a picture.
    [[nodiscard]] static kernel::Result<Sketch2DData> ImportPdf(const std::filesystem::path& path, int page = 1);
    [[nodiscard]] static kernel::Result<int> CountPdfPages(const std::filesystem::path& path);

    [[nodiscard]] static kernel::Result<bool> ExportDrawingPdf2D(
        const Drawing2D& drawing,
        const std::filesystem::path& path,
        const std::string& title = "Spark Designer Drawing");

    [[nodiscard]] static kernel::Result<bool> ExportDrawingDxf(
        const Drawing2D& drawing,
        const std::filesystem::path& path);
    /// Lines, polylines, circles, arcs, ellipses, splines and points of the model, also in blocks.
    [[nodiscard]] static kernel::Result<Sketch2DData> ImportDxf(
        const std::filesystem::path& path, DrawingNotes notes = DrawingNotes::LeaveOut);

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
        const std::string& title = "Spark Designer 3D Assembly",
        double linearDeflection = 0.1);
};

} // namespace spark3d::io
