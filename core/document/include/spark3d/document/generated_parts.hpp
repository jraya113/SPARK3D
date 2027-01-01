#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/generators/bearings.hpp"
#include "spark3d/generators/bolts.hpp"
#include "spark3d/generators/cams.hpp"
#include "spark3d/generators/drives.hpp"
#include "spark3d/generators/gears.hpp"
#include "spark3d/generators/seals.hpp"
#include "spark3d/generators/shafts.hpp"
#include "spark3d/generators/splines.hpp"
#include "spark3d/generators/springs.hpp"
#include "spark3d/generators/tracks.hpp"

#include <vector>

namespace spark3d::document {

// What the numbers of a feature say about the part that it makes. The values that a feature leaves
// out have the same defaults here as in the model.

[[nodiscard]] generators::GearSpec GearsOf(const FeatureNode& feature);
[[nodiscard]] generators::ShaftSpec ShaftOf(const FeatureNode& feature);
[[nodiscard]] generators::SpringSpec SpringOf(const FeatureNode& feature);
/// From where a spring stands to the face that presses on its other end. Fails unless both are parallel.
[[nodiscard]] kernel::Result<double> SpringGap(const kernel::Plane3& stand, const kernel::Plane3& end);
[[nodiscard]] generators::DriveSpec DriveOf(const FeatureNode& feature);
[[nodiscard]] generators::TrackSpec TrackOf(const FeatureNode& feature);
/// Makes and measures the parts of a Track, which takes long on a tablet. May run on any thread, because it touches no
/// document. Afterwards the feature only has to put copies of them in place.
std::vector<kernel::Shape> MakeTrackAhead(const FeatureNode& feature);
[[nodiscard]] generators::CamSpec CamOf(const FeatureNode& feature);
[[nodiscard]] generators::SplineSpec SplineOf(const FeatureNode& feature);

/// What a BeltDrive makes, in kMake.
enum class DriveParts { Everything, WithoutBelt, OnlyBelt };
/// The same for a Track. OnlyLink is one link for a 3D printer, with its pin beside it.
enum class TrackParts { Everything,
                        WithoutTrack,
                        OnlyTrack,
                        OnlyLink };

} // namespace spark3d::document
