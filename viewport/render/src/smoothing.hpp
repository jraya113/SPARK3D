#pragma once

#include "spark3d/render/vec.hpp"

#include <vector>

namespace spark3d::render {

/// What is known about each pixel of an unfinished picture.
struct PixelFacts {
    Vec3f light;           // The average so far
    float variance = 0.0F; // Of the brightness of that average
    Vec3f color;           // Of the material that the pixel shows
    Vec3f normal;
};

/// Takes out single bright dots: light that a pixel found by rare luck and its neighbors did not.
/// With more passes the pixels agree by themselves, and more is let through.
void RemoveDots(std::vector<PixelFacts>& pixels, int width, int height, int passes);

/// Takes out grain by averaging neighbors that show the same surface. Differences that are larger
/// than the expected grain stay, so the picture changes less and less as passes are added
/// (after Dammertz et al. 2010 and Schied et al. 2017).
void RemoveGrain(std::vector<PixelFacts>& pixels, int width, int height);

} // namespace spark3d::render
