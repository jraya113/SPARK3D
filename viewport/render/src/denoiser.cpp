#include "denoiser.hpp"

#ifdef SPARK3D_HAS_DENOISER
#include <OpenImageDenoise/oidn.hpp>
#endif

#include <cstddef>

namespace spark3d::render {

#ifdef SPARK3D_HAS_DENOISER

namespace {

/// Starting it takes a moment, so there is one for the whole program. Empty on old processors.
const oidn::DeviceRef& Device() {
    static const oidn::DeviceRef device = [] {
        oidn::DeviceRef made = oidn::newDevice(oidn::DeviceType::CPU);
        if (made) {
            made.set("setAffinity", false); // The renderer works at the same time.
            made.commit();
            const char* message = nullptr;
            if (made.getError(message) != oidn::Error::None) {
                made = {};
            }
        }
        return made;
    }();
    return device;
}

} // namespace

bool Denoise(std::vector<PixelFacts>& pixels, int width, int height) {
    if (!Device() || pixels.empty()) {
        return false;
    }
    oidn::DeviceRef device = Device();
    const auto columns = static_cast<std::size_t>(width);
    const auto lines = static_cast<std::size_t>(height);
    std::vector<Vec3f> clean(pixels.size());
    oidn::FilterRef filter = device.newFilter("RT");
    const auto input = [&](const char* name, std::size_t offset) {
        filter.setImage(name, pixels.data(), oidn::Format::Float3, columns, lines, offset, sizeof(PixelFacts));
    };
    input("color", offsetof(PixelFacts, light));
    input("albedo", offsetof(PixelFacts, color));
    input("normal", offsetof(PixelFacts, normal));
    filter.setImage("output", clean.data(), oidn::Format::Float3, columns, lines);
    filter.set("hdr", true);
    filter.commit();
    filter.execute();
    const char* message = nullptr;
    if (device.getError(message) != oidn::Error::None) {
        return false;
    }
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i].light = clean[i];
    }
    return true;
}

#else

bool Denoise(std::vector<PixelFacts>& /*pixels*/, int /*width*/, int /*height*/) {
    return false;
}

#endif

} // namespace spark3d::render
