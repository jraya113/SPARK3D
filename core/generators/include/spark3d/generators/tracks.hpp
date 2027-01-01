#pragma once

#include "spark3d/generators/gears.hpp"
#include "spark3d/kernel/kernel_types.hpp"

// Tracks of vehicles: links that turn on pins, with pads for the ground, and the two wheels that they run on.
// Sizes are in mm.
namespace spark3d::generators {

/// What a link has on its outer side. The numbers are stored in saved documents, so append and never reorder.
enum class TrackPad { None,
                      Flat,     // Covers the link, for hard floors
                      Bar,      // A bar across, for soft ground
                      Chevron }; // A bar that is bent to a V

struct TrackSpec {
    double pitch = 12.0; // From pin to pin
    int teeth = 10;      // Of the wheels
    int matingTeeth = 10;
    double centerDistance = 120.0; // Changes a little, so that whole links fit
    double width = 25.0;
    double thickness = 5.0; // Of a link, without its pad
    double pin = 1.75;      // Diameter. This one fits a piece of filament
    double play = 0.3;      // Between parts that turn on each other
    double window = 8.0;    // Width of the opening for the teeth of the wheels
    TrackPad pad = TrackPad::Bar;
    double padHeight = 2.0;

    bool operator==(const TrackSpec&) const = default;
};

struct TrackFacts {
    double diameter = 0.0; // Of the circles through the pins
    double matingDiameter = 0.0;
    double driveDiameter = 0.0; // A wheel of this size would go as far in one turn as the first wheel
    double height = 0.0;        // Over the larger wheel with its track
    double centerDistance = 0.0; // The one that is used
    double groundLength = 0.0;   // How much of the track lies on flat ground
    double length = 0.0;         // Of the whole track
    int links = 0;
};
[[nodiscard]] kernel::Result<TrackFacts> DescribeTrack(const TrackSpec& spec);

/// The wheels and the track of the last specs are kept, so that the same ones again take no time. Any thread may ask.
///
/// The first wheel turns around the Z axis and the second one lies on the +X side. The middle of all of them is at Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeTrackWheel(const TrackSpec& spec, bool second, const GearBody& body = {});
/// All links with their pins.
[[nodiscard]] kernel::Result<kernel::Shape> MakeTrack(const TrackSpec& spec);
/// One link as it lies in a 3D printer: on the XY plane, with its pad on top.
[[nodiscard]] kernel::Result<kernel::Shape> MakeTrackLink(const TrackSpec& spec);
/// Its pin, lying beside the link.
[[nodiscard]] kernel::Result<kernel::Shape> MakeTrackPin(const TrackSpec& spec);

} // namespace spark3d::generators
