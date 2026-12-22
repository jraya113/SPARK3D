#pragma once

#include "smoothing.hpp"

namespace spark3d::render {

/// Takes out grain with Open Image Denoise. Returns false and leaves the pixels alone when it is not
/// in this build or does not run on this computer. Several threads may call it.
[[nodiscard]] bool Denoise(std::vector<PixelFacts>& pixels, int width, int height);

} // namespace spark3d::render
