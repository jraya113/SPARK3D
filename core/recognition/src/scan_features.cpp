// Turns a solid that was made from a 3D scan into features with sizes that can be changed.
#include "spark3d/recognition/scan_features.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_cover.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/scan/deviation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::recognition {

using document::CommandResult;
using document::FeatureNode;
using document::FeatureType;
using document::ICommandSession;

namespace {

using Out = kernel::Result<ScanRecognition>;

constexpr std::size_t kMostFaces = 300; // Solids from sculpted scans have more, and nothing is found in them after minutes.

double SlackOf(const FeatureNode& solid, const kernel::Triangles& scan) {
    if (const auto gap = solid.parameters.find(document::param::kGap); gap != solid.parameters.end()) {
        return 0.5 * gap->second;
    }
    const auto cover = document::ScanCoverOf(solid.text, scan);
    return cover ? cover->limit : 0.0;
}

/// The distance that 98 of 100 points of the scan keep, or below 0.
double DistanceFrom(const kernel::Triangles& scan, const kernel::Shape& part) {
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(part);
    if (!box) {
        return -1.0;
    }
    const double size = std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()});
    // So fine that the facets do not count as differences
    const auto model = kernel::MeshFromShape(part, std::clamp(2.0e-5 * size, 1.0e-3, 0.05));
    if (!model) {
        return -1.0;
    }
    const double most = 0.1 * size;
    auto found = scan::DistancesTo(scan.points, model.value, most);
    if (!found || found.value.empty()) {
        return -1.0;
    }
    for (auto& each : found.value) {
        each = std::isfinite(each) ? std::abs(each) : most;
    }
    const auto place = found.value.begin() + static_cast<std::ptrdiff_t>(found.value.size() * 98 / 100);
    std::nth_element(found.value.begin(), place, found.value.end());
    return *place;
}

/// The features instead of the solid and its Fillet steps
CommandResult PutInPlace(ICommandSession& session, const ScanRecognition& recognition) {
    const auto& ids = recognition.replacedFeatureIds;
    for (std::size_t i = ids.size(); i-- > 1;) {
        if (auto removed = session.RemoveFeature(ids[i]); !removed.ok) {
            return removed;
        }
    }
    return session.ReplaceFeature(ids.front(), recognition.found.features);
}

} // namespace

std::string ScanSolidOf(const ICommandSession& session, std::string_view bodyId) {
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::ScanSolid && f.outputBodyId == bodyId && document::IsActive(f)) {
            return f.id;
        }
    }
    return {};
}

kernel::Result<ScanRecognition> RecognizeScan(const ICommandSession& session, std::string_view scanSolidId, const ScanRecognitionOptions& options) {
    const auto features = session.ListFeatures();
    const auto solid = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == scanSolidId; });
    if (solid == features.end() || solid->type != FeatureType::ScanSolid || !document::IsActive(*solid)) {
        return Out::Failure("Select a solid that was made from a scan");
    }
    ScanRecognition out;
    out.replacedFeatureIds.push_back(solid->id);
    auto next = std::next(solid);
    for (; next != features.end() && document::IsActive(*next) && next->type == FeatureType::Fillet && next->targetBodyId == solid->outputBodyId; ++next) {
        out.replacedFeatureIds.push_back(next->id);
    }
    // Later steps stay, so the search needs the part as it was before them.
    const auto then = session.Copy();
    if (next != features.end()) {
        if (const auto moved = then->MoveEndOfPart(next->id); !moved.ok) {
            return Out::Failure(moved.error);
        }
    }
    const auto part = then->GetBodyShape(solid->outputBodyId);
    if (!part) {
        return Out::Failure(part.error);
    }
    if (const auto faces = kernel::KernelAdapter::EnumerateFaces(part.value).size(); faces > kMostFaces) {
        return Out::Failure("This solid has " + std::to_string(faces) + " faces, and the search works on up to " + std::to_string(kMostFaces) +
                            ". It is meant for parts with flat and round faces, such as brackets and shafts");
    }
    const auto scanBody = then->GetBodyShape(solid->toolBodyId);
    if (!scanBody || !kernel::IsMesh(scanBody.value)) {
        return Out::Failure(scanBody ? "The scan has to be a mesh" : scanBody.error);
    }
    const auto scan = kernel::TrianglesOf(scanBody.value);

    RecognitionOptions how;
    how.bodyId = solid->outputBodyId;
    how.firstFeatureNumber = session.NextFeatureNumber();
    how.secondsAtMost = options.secondsAtMost;
    how.cancelled = options.cancelled;
    how.roundTo = options.roundTo;
    how.slack = out.slack = SlackOf(*solid, scan);
    auto found = RecognizeFeatures(part.value, how);
    if (!found) {
        return Out::Failure(found.error);
    }
    out.found = std::move(found.value);

    // The errors of the scan and those of the sizes together
    if (PutInPlace(*then, out).ok) {
        if (const auto rebuilt = then->GetBodyShape(how.bodyId)) {
            out.fromScan = DistanceFrom(scan, rebuilt.value);
        }
    }
    return Out::Success(std::move(out));
}

CommandResult UseScanFeatures(ICommandSession& session, const ScanRecognition& recognition) {
    const auto& ids = recognition.replacedFeatureIds;
    const auto solid = ids.empty() ? std::nullopt : session.GetFeature(ids.front());
    if (!solid) {
        return CommandResult::Failure("FindFeatures", "The solid of the scan is gone");
    }
    auto replaced = PutInPlace(session, recognition);
    if (!replaced.ok) {
        return replaced;
    }
    // All surfaces at once, because every change builds the whole document again.
    const std::set<std::string> surfaces(solid->toolBodyIds.begin(), solid->toolBodyIds.end());
    auto without = session.ExportState();
    std::erase_if(without.features, [&](const FeatureNode& f) {
        return surfaces.contains(f.outputBodyId) && (f.type == FeatureType::FittedSurface || f.type == FeatureType::FreeSurface);
    });
    const auto smaller = session.Copy();
    if (const auto loaded = smaller->LoadState(without); loaded.ok && loaded.failedFeatureIds.empty()) {
        if (auto taken = session.Adopt("FindFeatures", *smaller); !taken.ok) {
            return taken;
        }
    } // Else another step needs one of them, and they stay.
    return replaced;
}

} // namespace spark3d::recognition
