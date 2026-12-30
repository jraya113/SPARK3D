#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <string>
#include <vector>

namespace spark3d::generators {

/// Kinds of sections for frames. Saved documents hold their numbers, so append and never reorder.
enum class ProfileFamily {
    Ipe,
    Hea,
    Heb,
    Upe,
    EqualAngle,
    SquareTube,
    RectangularTube,
    RoundTube,
    FlatBar,
    RoundBar,
    SquareBar,
    WideFlangeUs,
    SquareTubeUs,
    AngleUs,
    Hem,
    Ipn, // Beams and channels from here on may have sloped flanges.
    Upn,
    UnequalAngle,
    Tee,
    StandardBeamUs,
    ChannelUs,
    MiscChannelUs,
    BearingPileUs,
    TeeUs, // Cut from a W beam
    UnequalAngleUs,
    RectangularTubeUs,
    PipeUs,
    FlatBarUs,
    RoundBarUs,
    SquareBarUs,
    TSlot, // Aluminum extrusions
    VSlot,
    TSlotUs,
};
inline constexpr int kProfileFamilies = 33;
[[nodiscard]] constexpr bool IsExtrusion(ProfileFamily family) {
    return family == ProfileFamily::TSlot || family == ProfileFamily::VSlot || family == ProfileFamily::TSlotUs;
}

/// Sizes in mm. What a family has no use for is 0.
struct ProfileSize {
    std::string name; // "IPE 100"
    double height = 0.0;
    double width = 0.0;
    double web = 0.0;    // Thickness of the web, or the wall of a tube or angle
    double flange = 0.0; // Thickness of the flanges
    double root = 0.0;   // Radius between web and flange, or the outer corner of a tube
    double toe = 0.0;    // Radius at the tips of sloped flanges
    int layout = 0;      // How the slots of an extrusion lie. Only slot_profiles.cpp reads it
};

[[nodiscard]] std::string ProfileFamilyName(ProfileFamily family);

/// The sizes of a family. Saved documents hold their place in this list, so append and never reorder.
[[nodiscard]] const std::vector<ProfileSize>& ProfileSizes(ProfileFamily family);
/// Their places in that list from the smallest to the largest, by the numbers in their names.
[[nodiscard]] std::vector<std::size_t> SizesInOrder(ProfileFamily family);

/// The edges of the section, with u across and v up, around the middle of its width and height.
struct ProfileOutline {
    std::vector<kernel::ProfileCurve> outer;
    std::vector<std::vector<kernel::ProfileCurve>> inner; // Each hollow is a loop of its own
};
[[nodiscard]] ProfileOutline OutlineOf(ProfileFamily family, const ProfileSize& size);

/// The area of the section in mm^2.
[[nodiscard]] double SectionArea(ProfileFamily family, const ProfileSize& size);

} // namespace spark3d::generators
