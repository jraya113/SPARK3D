#pragma once

#include "spark3d/assembly/assembly_types.hpp"
#include "spark3d/io/io_types.hpp"
#include "spark3d/presentation/presentation_types.hpp"

#include <atomic>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spark3d::presentation {

/// Headless assembly work-instructions, collision-aware sequencing, MBOM/BOP,
/// and multi-format publishing engine. Zero Qt dependencies.
class PresentationEngine {
public:
    // --- Step sequencer & living-model synchronization ---
    static void AddOrUpdateStep(PresentationDocument& doc, const BuildStep& step);
    static void SortSteps(PresentationDocument& doc);

    /// Synchronizes step part references against the latest stable CAD body IDs.
    /// Returns IDs of any steps referencing removed parts so engineers can review them.
    [[nodiscard]] static std::vector<std::string> SyncWithLivingModel(
        PresentationDocument& doc,
        const std::vector<std::string>& activeBodyIds);

    /// Populates partCatalog from BOM rows and links instanced XCAF components into
    /// presentation steps (seeding base transforms when empty). Returns IDs of any
    /// steps referencing removed instance IDs or part numbers.
    [[nodiscard]] static std::vector<std::string> SyncFromAssemblyInstances(
        PresentationDocument& doc,
        const std::vector<assembly::ComponentInstance>& instances,
        const std::vector<assembly::BomRow>& bom);

    // --- Serialization (JSON) ---
    [[nodiscard]] static kernel::Result<std::string> SerializeJson(
        const PresentationDocument& doc);
    [[nodiscard]] static kernel::Result<PresentationDocument> DeserializeJson(
        const std::string& jsonText);
    [[nodiscard]] static kernel::Result<bool> SaveJson(
        const PresentationDocument& doc,
        const std::filesystem::path& path);
    [[nodiscard]] static kernel::Result<PresentationDocument> LoadJson(
        const std::filesystem::path& path);

    // --- Collision-aware clearance check & auto-sequencing (OCCT BRepExtrema_DistShapeShape) ---
    [[nodiscard]] static kernel::Result<CollisionResult> CheckClearance(
        const kernel::Shape& movingShape,
        const kernel::Shape& obstacleShape,
        const std::string& movingPartId = "moving",
        const std::string& obstaclePartId = "obstacle",
        double clearanceThreshold = 1.0e-3);

    /// Sweeps `movingShape` along `direction * distance` and flags the first interference
    /// against any shape in `obstacles`.
    [[nodiscard]] static std::vector<CollisionResult> CheckInsertionSweep(
        const kernel::Shape& movingShape,
        const std::string& movingPartId,
        const kernel::Vec3& direction,
        double distance,
        int samples,
        const std::map<std::string, kernel::Shape>& obstacles,
        double clearanceThreshold = 1.0e-3);

    /// Orders parts into a collision-free disassembly/build sequence along the provided
    /// extraction vector (checks each candidate against all remaining parts). Parts that
    /// slide along each other without overlapping do not block each other. Uses no shared
    /// state, so it can run on a worker thread; setting `cancelToken` from another thread
    /// stops it soon after and returns an empty sequence.
    [[nodiscard]] static std::vector<std::string> AutoSequenceParts(
        const std::map<std::string, kernel::Shape>& parts,
        const kernel::Vec3& extractionDirection,
        double sweepDistance,
        int samples = 10,
        const std::atomic<bool>* cancelToken = nullptr);

    // --- Manufacturing metadata (MBOM & BOP) ---
    [[nodiscard]] static std::vector<MbomRow> GenerateMbom(const PresentationDocument& doc);
    [[nodiscard]] static std::vector<BopRow> GenerateBop(const PresentationDocument& doc);

    // --- Multi-format publishing ---
    /// Generates a standalone, touch-friendly HTML manual with a step-by-step view, MBOM,
    /// and BOP tables. The assembly GLB is embedded as base64 data, but the page has no 3D
    /// view yet. Document text is treated as untrusted: it is shown as plain text and a
    /// Content-Security-Policy blocks every script except the page's own.
    [[nodiscard]] static kernel::Result<bool> ExportInteractiveHtml(
        const PresentationDocument& doc,
        const io::AssemblyDocument& assembly,
        const std::filesystem::path& path,
        double linearDeflection = 0.2);

    /// Generates a printable step-by-step PDF work instruction manual via libHaru,
    /// including step instructions, torque/tool/consumable tables, MBOM, and BOP.
    [[nodiscard]] static kernel::Result<bool> ExportWorkInstructionPdf(
        const PresentationDocument& doc,
        const std::filesystem::path& path);

    /// Encodes a step frame directory into WebM or MP4 via out-of-process ffmpeg.
    /// Returns a clear diagnostic error if ffmpeg is not installed on PATH.
    [[nodiscard]] static kernel::Result<bool> ExportStepVideo(
        const PresentationDocument& doc,
        const std::filesystem::path& framesDir,
        const std::filesystem::path& outputPath,
        const VideoExportOptions& options = {});
};

} // namespace spark3d::presentation
