// Threads that are cut into the solid.
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>

using namespace spark3d;
using kernel::KernelAdapter;

namespace {

constexpr double kSize = 9.525; // 3/8 inch
constexpr double kCoarse = 25.4 / 16.0;
constexpr double kFine = 25.4 / 24.0;

/// A plate of 40 x 40 mm with a tapped hole through its middle.
struct Tapped {
    kernel::Shape drilled;
    kernel::Result<kernel::Shape> threaded;
};

Tapped TapPlate(double thickness, double pitch, bool fromFarEnd = false) {
    Tapped out;
    const auto plate = KernelAdapter::MakeBox(40.0, 40.0, thickness);
    kernel::HoleSpec hole;
    hole.axis = {{20.0, 20.0, thickness}, {0.0, 0.0, -1.0}};
    hole.diameter = kSize - pitch;
    hole.throughAll = true;
    const auto drilled = KernelAdapter::MakeHole(plate.value, hole);
    EXPECT_TRUE(drilled) << drilled.error;
    out.drilled = drilled.value;
    const auto faces = KernelAdapter::EnumerateFaces(out.drilled);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (faces[i].surfaceType == kernel::FaceSurfaceType::Cylinder) {
            out.threaded = kernel::CutThread(out.drilled, {static_cast<int>(i), pitch, thickness, fromFarEnd, false});
        }
    }
    return out;
}

double Volume(const kernel::Shape& shape) { return KernelAdapter::ComputeVolume(shape).value; }

struct Case {
    double thickness;
    double pitch;
    bool fromFarEnd;
};

class CutThreadTest : public ::testing::TestWithParam<Case> {};

/// One face that wound around many times got wrong triangles in some of these plates: flat pieces across
/// the hole and dark holes in the wall.
TEST_P(CutThreadTest, IsDrawnAsItIs) {
    const auto [thickness, pitch, fromFarEnd] = GetParam();
    const auto plate = TapPlate(thickness, pitch, fromFarEnd);
    ASSERT_TRUE(plate.threaded) << plate.threaded.error;
    EXPECT_TRUE(KernelAdapter::Validate(plate.threaded.value).isValid);
    const double groove = Volume(plate.drilled) - Volume(plate.threaded.value);
    const double perTurn = groove * pitch / thickness;
    // The groove of ISO 68-1 below a hole of this size
    const double depth = 0.625 * std::sqrt(3.0) / 2.0 * pitch;
    const double middle = 0.5 * (kSize - pitch) + depth * (7.0 / 16.0 + 0.25) / (3.0 * (7.0 / 16.0 + 0.125));
    EXPECT_NEAR(perTurn, depth * (9.0 / 16.0) * pitch * 2.0 * std::numbers::pi * middle, 0.005 * perTurn);

    for (const double angle : {0.35, 0.1}) {
        const auto drilled = io::IoPipeline::TessellateShape(plate.drilled, 0.2, angle);
        const auto threaded = io::IoPipeline::TessellateShape(plate.threaded.value, 0.2, angle);
        ASSERT_TRUE(drilled && threaded);
        const double drawn = io::IoPipeline::ComputeMeshVolume(drilled.value) - io::IoPipeline::ComputeMeshVolume(threaded.value);
        EXPECT_NEAR(drawn, groove, 0.03 * groove) << "with corners of " << angle;
    }
}

INSTANTIATE_TEST_SUITE_P(Holes, CutThreadTest,
                         ::testing::Values(Case{3.175, kCoarse, false}, Case{12.7, kCoarse, false}, Case{31.75, kCoarse, false},
                                           Case{20.0, kFine, true}, Case{20.74, kFine, false}, Case{42.723, kFine, false},
                                           Case{76.2, kFine, false}));

} // namespace
