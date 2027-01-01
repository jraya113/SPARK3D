#include "reference_results.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::sheetmetal;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;
using spark3d::tests::ReferenceResults;

int EdgeAt(const Shape& shape, const Vec3& middle) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (std::hypot(edge.midpoint.x - middle.x, edge.midpoint.y - middle.y, edge.midpoint.z - middle.z) < 0.01) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "No edge there";
    return -1;
}

Shape Folded(const Shape& sheet, const Vec3& edge, double height, double angle, double radius) {
    EdgeFoldSpec spec;
    spec.edges = {EdgeAt(sheet, edge)};
    spec.steps = {SheetMetalEngine::FlangeStep(height, angle, radius, 1.5).value};
    const auto fold = SheetMetalEngine::FoldAtEdges(sheet, spec, SheetMetalRule{1.5, radius});
    EXPECT_TRUE(fold) << fold.error;
    return KernelAdapter::Boolean(sheet, fold.value.added, BooleanOp::Fuse).value;
}

void CheckFlat(ReferenceResults& saved, const std::string& name, const Shape& sheet) {
    saved.Check(name + ": volume", KernelAdapter::ComputeVolume(sheet).value);
    const auto development = SheetMetalEngine::Develop(sheet, {});
    ASSERT_TRUE(development) << development.error;
    const auto flat = SheetMetalEngine::MakeFlatPattern(development.value);
    ASSERT_TRUE(flat) << flat.error;
    // Which side lies along X is not fixed.
    const auto [shorter, longer] = std::minmax(flat.value.lengthMm, flat.value.widthMm);
    saved.Check(name + ": longer side", longer);
    saved.Check(name + ": shorter side", shorter);
    saved.Check(name + ": area", flat.value.areaMm2);
    saved.Check(name + ": number of lines", static_cast<double>(flat.value.outline.size()));
    auto bends = flat.value.bends;
    std::ranges::sort(bends, [](const auto& a, const auto& b) { return std::pair(a.angleDeg, a.radiusMm) < std::pair(b.angleDeg, b.radiusMm); });
    for (std::size_t i = 0; i < bends.size(); ++i) {
        const std::string bend = name + ": bend " + std::to_string(i + 1);
        saved.Check(bend + ", angle", bends[i].angleDeg);
        saved.Check(bend + ", radius", bends[i].radiusMm);
        saved.Check(bend + ", allowance", bends[i].bendAllowanceMm);
        saved.Check(bend + ", deduction", bends[i].bendDeductionMm);
    }
}

TEST(ReferenceResultsTest, FlatPatterns) {
    ReferenceResults saved("sheet_metal", ReferenceResults::kGeometry);
    const Shape plate = KernelAdapter::MakeBox(100.0, 60.0, 1.5).value;
    const Shape angle = Folded(plate, {100.0, 30.0, 1.5}, 25.0, 90.0, 2.0);
    CheckFlat(saved, "angle", angle);
    const Shape channel = Folded(angle, {0.0, 30.0, 1.5}, 30.0, 60.0, 4.0);
    CheckFlat(saved, "channel", channel);

    PunchSpec punch;
    punch.places = {{50.0, 30.0, 1.5}, {70.0, 30.0, 1.5}};
    punch.kind = PunchKind::Slot;
    punch.lengthMm = 12.0;
    punch.widthMm = 5.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(channel)) {
        if (face.normal.z > 0.99 && std::abs(face.centroid.z - 1.5) < 0.01) {
            punch.face = face.index;
        }
    }
    const auto cut = SheetMetalEngine::Punch(channel, punch);
    ASSERT_TRUE(cut) << cut.error;
    CheckFlat(saved, "channel with slots", KernelAdapter::Boolean(channel, cut.value.removed, BooleanOp::Cut).value);

    saved.Check("allowance", SheetMetalEngine::ComputeBendAllowance(3.0, 2.0, 120.0, 0.42));
    saved.Check("setback", SheetMetalEngine::ComputeOutsideSetback(3.0, 2.0, 120.0));
    saved.Check("deduction", SheetMetalEngine::ComputeBendDeduction(3.0, 2.0, 120.0, 0.42));
}

} // namespace
