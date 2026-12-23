// The plates, guides and screws around the two halves of a mold.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/generators/mold_base.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mold_cavities.hpp"
#include "spark3d/kernel/mold_cooling.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <gtest/gtest.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::kernel;
using generators::MakeMoldBase;
using generators::MoldBase;
using generators::MoldBaseSpec;

Shape Made(const Result<Shape>& result) {
    EXPECT_TRUE(result) << result.error;
    return result.value;
}
Shape Box(double dx, double dy, double dz, const Vec3& at = {}) {
    return Made(KernelAdapter::MakeBox(dx, dy, dz, at));
}
double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}
BoundingBox BoundsOf(const Shape& shape) {
    const auto box = KernelAdapter::ComputeBoundingBox(shape);
    EXPECT_TRUE(box) << box.error;
    return box.value;
}
bool Apart(const BoundingBox& a, const BoundingBox& b) {
    constexpr double kTouch = 1.0e-3;
    return a.max.x < b.min.x + kTouch || b.max.x < a.min.x + kTouch || a.max.y < b.min.y + kTouch || b.max.y < a.min.y + kTouch ||
           a.max.z < b.min.z + kTouch || b.max.z < a.min.z + kTouch;
}
int CountOf(const MoldBase& base, const std::string& start) {
    return static_cast<int>(std::ranges::count_if(base.parts, [&](const auto& part) { return part.name.starts_with(start); }));
}
const Shape& PartOf(const MoldBase& base, const std::string& start) {
    const auto found = std::ranges::find_if(base.parts, [&](const auto& part) { return part.name.starts_with(start); });
    EXPECT_NE(found, base.parts.end()) << start;
    return found->shape;
}

/// Every part is one solid, and no two of them, or the halves, share space. Screws may bite into the
/// hole of their thread.
void ExpectFits(const MoldBase& base, const std::vector<Shape>& halves) {
    std::vector<generators::MoldBasePart> all = base.parts;
    for (const auto& half : halves) {
        all.push_back({"Half", half});
    }
    std::vector<BoundingBox> boxes;
    for (const auto& part : all) {
        const auto report = KernelAdapter::Validate(part.shape);
        EXPECT_TRUE(report.isValid && report.solidCount == 1) << part.name << ": " << report.message;
        boxes.push_back(BoundsOf(part.shape));
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
        for (std::size_t k = i + 1; k < all.size(); ++k) {
            if (Apart(boxes[i], boxes[k])) {
                continue;
            }
            const auto common = KernelAdapter::Boolean(all[i].shape, all[k].shape, BooleanOp::Common);
            const double shared = common ? VolumeOf(common.value) : 0.0;
            const bool screw = all[i].name.starts_with("Screw") || all[k].name.starts_with("Screw");
            const bool threaded = screw && all[i].name.find("plate") != std::string::npos;
            EXPECT_LT(shared, threaded ? 0.35 * VolumeOf(all[k].shape) : 0.5) << all[i].name << " and " << all[k].name;
        }
    }
}

struct Halves {
    Shape core;
    Shape cavity;
};
Halves SplitCup(double shrink = 0.0) {
    const Shape cup = Made(KernelAdapter::Boolean(Box(60, 40, 30), Box(54, 34, 27, {3, 3, 0}), BooleanOp::Cut));
    MoldSpec spec;
    spec.shrinkage = shrink;
    const auto mold = SplitMold(cup, spec);
    EXPECT_TRUE(mold) << mold.error;
    return {mold.value.core, mold.value.cavity};
}

TEST(MoldBaseTest, EverythingFitsAroundTheHalves) {
    const auto halves = SplitCup(); // Blocks of 120 x 100
    const auto base = MakeMoldBase(halves.core, halves.cavity, {});
    ASSERT_TRUE(base) << base.error;
    ExpectFits(base.value, {halves.core, halves.cavity});
    EXPECT_DOUBLE_EQ(base.value.width, 246.0) << "the guides stand on the narrow side";
    EXPECT_DOUBLE_EQ(base.value.length, 156.0);
    EXPECT_EQ(base.value.parts[3].name, "Support plate 246 x 156 x 35");
    EXPECT_DOUBLE_EQ(base.value.stroke, 32.0) << "27 of the core and 5 more";
    EXPECT_EQ(CountOf(base.value, "Guide pillar"), 4);
    EXPECT_EQ(CountOf(base.value, "Guide bush"), 4);
    EXPECT_EQ(CountOf(base.value, "Return pin"), 4);
    EXPECT_EQ(CountOf(base.value, "Screw M12"), 8);
    EXPECT_EQ(CountOf(base.value, "Screw M6"), 4);
    EXPECT_EQ(CountOf(base.value, "Spacer block"), 2);
    // From the bottom: 25, 5, 20, 15, 32, 35, then the halves of 30 and 60, and 25
    EXPECT_DOUBLE_EQ(base.value.height, 247.0);
    const auto ring = BoundsOf(PartOf(base.value, "Locating ring"));
    const auto bottom = BoundsOf(PartOf(base.value, "Clamping plate, ejector"));
    EXPECT_NEAR(ring.min.z - bottom.min.z, 247.0, 1.0e-3);
    EXPECT_NEAR(bottom.SizeX(), 286.0, 1.0e-3);
}

TEST(MoldBaseTest, FollowsTheMoldInEveryDirectionAndWhenOpen) {
    const auto halves = SplitCup();
    const auto turn = [](const Shape& shape, const Vec3& axis, double angle) { return Made(RotateShape(shape, {{0, 0, 0}, axis}, angle)); };
    const auto reference = MakeMoldBase(halves.core, halves.cavity, {});
    ASSERT_TRUE(reference) << reference.error;
    struct Case {
        Vec3 axis;
        double angle;
        Vec3 pull;
    };
    for (const auto& each : {Case{{1, 0, 0}, 90, {0, -1, 0}}, Case{{0, 1, 0}, 90, {1, 0, 0}}, Case{{1, 0, 0}, 180, {0, 0, -1}}}) {
        const Shape core = turn(halves.core, each.axis, each.angle);
        const Vec3 open{30 * each.pull.x, 30 * each.pull.y, 30 * each.pull.z};
        const Shape cavity = Made(TranslateShape(turn(halves.cavity, each.axis, each.angle), open));
        MoldBaseSpec spec;
        spec.pull = each.pull;
        const auto base = MakeMoldBase(core, cavity, spec);
        ASSERT_TRUE(base) << base.error;
        EXPECT_EQ(base.value.parts.size(), reference.value.parts.size());
        EXPECT_DOUBLE_EQ(base.value.height, reference.value.height);
        ExpectFits(base.value, {core, cavity});
    }
}

TEST(MoldBaseTest, CoolingBoresAndTheSprueStayOpen) {
    auto halves = SplitCup();
    CoolingSpec cooling;
    cooling.along = {1, 0, 0};
    for (Shape* half : {&halves.core, &halves.cavity}) {
        cooling.pull = half == &halves.core ? Vec3{0, 0, 1} : Vec3{0, 0, -1};
        const auto bores = PlanCooling(*half, cooling);
        ASSERT_TRUE(bores) << bores.error;
        *half = Made(KernelAdapter::MakeHoles(*half, CoolingHoles(bores.value, cooling)));
    }
    HoleSpec sprue;
    sprue.diameter = 5.0;
    sprue.axis = {{30, 20, 60}, {0, 0, -1}};
    sprue.depth = 25.0;
    halves.cavity = Made(KernelAdapter::MakeHoles(halves.cavity, {sprue}));
    for (const bool turned : {false, true}) {
        MoldBaseSpec spec;
        spec.turned = turned;
        const auto base = MakeMoldBase(halves.core, halves.cavity, spec);
        ASSERT_TRUE(base) << base.error;
        ExpectFits(base.value, {halves.core, halves.cavity});
        // A rod through the middle of each bore meets no plate.
        const auto edges = KernelAdapter::EnumerateEdges(halves.core);
        int seen = 0;
        for (const auto& edge : edges) {
            if (edge.curveType == EdgeCurveType::Circle && std::abs(edge.axis.x) > 0.99 && edge.closed) {
                const Shape rod = Made(KernelAdapter::MakeCylinder(4.0, 400.0, {{-200, edge.center.y, edge.center.z}, {1, 0, 0}}));
                const auto common = KernelAdapter::Boolean(PartOf(base.value, "Core plate"), rod, BooleanOp::Common);
                EXPECT_LT(common ? VolumeOf(common.value) : 0.0, 1.0e-3);
                ++seen;
            }
        }
        EXPECT_GE(seen, 2);
        const Shape nozzle = Made(KernelAdapter::MakeCylinder(2.4, 100.0, {{30, 20, 60}, {0, 0, 1}}));
        for (const char* name : {"Clamping plate, cavity", "Locating ring"}) {
            const auto common = KernelAdapter::Boolean(PartOf(base.value, name), nozzle, BooleanOp::Common);
            EXPECT_LT(common ? VolumeOf(common.value) : 0.0, 1.0e-3) << name;
        }
    }
}

TEST(MoldBaseTest, LargeMoldsGetLargerGuidesAndScrews) {
    for (const double side : {200.0, 330.0}) {
        const auto mold = SplitMold(Box(side, side, 40), {});
        ASSERT_TRUE(mold) << mold.error;
        const auto base = MakeMoldBase(mold.value.core, mold.value.cavity, {});
        ASSERT_TRUE(base) << base.error;
        ExpectFits(base.value, {mold.value.core, mold.value.cavity});
        EXPECT_EQ(CountOf(base.value, side < 300 ? "Screw M16" : "Screw M20"), 8) << base.value.width;
    }
}

TEST(MoldBaseTest, SaysWhatIsWrong) {
    const auto halves = SplitCup();
    const auto error = [&](MoldBaseSpec spec) { return MakeMoldBase(halves.core, halves.cavity, spec).error; };
    MoldBaseSpec spec;
    spec.width = spec.length = 150.0;
    EXPECT_NE(error(spec).find("at least 204 mm across"), std::string::npos) << error(spec);
    EXPECT_NE(error(spec).find("148 mm along"), std::string::npos) << error(spec);
    spec = {};
    spec.pins = {{{30, 20, 0}, 4.0, 40.0}};
    EXPECT_NE(error(spec).find("at least 82 mm"), std::string::npos) << error(spec);
    spec.pins.front().behind = 90.0;
    const auto withPin = MakeMoldBase(halves.core, halves.cavity, spec);
    ASSERT_TRUE(withPin) << withPin.error;
    EXPECT_DOUBLE_EQ(withPin.value.stroke, 40.0);
    spec = {};
    spec.clampPlate = 8.0;
    EXPECT_NE(error(spec).find("too thin"), std::string::npos) << error(spec);
    spec = {};
    spec.pull = {0, 0, -1};
    EXPECT_FALSE(error(spec).empty()) << "the halves are the wrong way around";
    EXPECT_FALSE(MakeMoldBase(halves.core, Box(10, 10, 10), {}));
    EXPECT_FALSE(MakeMoldBase({}, halves.cavity, {}));
    const Shape large = Box(600, 600, 40);
    const auto mold = SplitMold(large, {});
    ASSERT_TRUE(mold);
    EXPECT_NE(MakeMoldBase(mold.value.core, mold.value.cavity, {}).error.find("Set a width"), std::string::npos);
}

class MoldBaseStepTest : public tests::SketchModelTest {};

TEST_F(MoldBaseStepTest, FollowsTheMoldAndItsPinsAndIsSaved) {
    document::FeatureNode mold;
    mold.type = document::FeatureType::MoldSplit;
    mold.targetBodyId = this->Box(60, 40, 30);
    mold.parameters = {{"opening", 100}};
    const auto moldId = Add(mold);
    const auto cavity = session.GetFeature(moldId)->outputBodyId;
    document::FeatureNode pins;
    pins.type = document::FeatureType::EjectorPins;
    pins.targetBodyId = cavity + ".core";
    pins.toolBodyId = cavity;
    pins.parameters = {{"count", 4}, {"diameter", 6}};
    const auto pinsId = Add(pins);

    document::FeatureNode base;
    base.type = document::FeatureType::MoldBase;
    base.targetBodyId = cavity + ".core";
    EXPECT_NE(session.AddFeature(base).error.find("cavity"), std::string::npos);
    base.toolBodyId = cavity;
    base.referenceFeatureId = pinsId;
    EXPECT_NE(session.AddFeature(base).error.find("too short"), std::string::npos);
    ASSERT_TRUE(session.SetParameter(pinsId, "behind", 90.0).ok);
    const auto before = session.ListBodies().size();
    const auto baseId = Add(base);
    const auto count = session.ListBodies().size();
    EXPECT_EQ(count - before, 9U + 4 + 4 + 4 + 8 + 4 + 1) << "plates, guides, bushes, return pins, screws of both sizes, ring";
    const auto retainer = [&](const document::DocumentSession& from) {
        for (const auto& body : from.ListBodies()) {
            if (body.name.starts_with("Ejector retainer plate")) {
                return body.volume;
            }
        }
        return 0.0;
    };
    const double four = retainer(session);
    ASSERT_TRUE(session.SetParameter(pinsId, "count", 2.0).ok);
    EXPECT_GT(retainer(session), four + 1000.0) << "two holes less";
    ASSERT_TRUE(session.SetParameter(moldId, "sideMargin", 60.0).ok) << "a larger base";
    EXPECT_GT(retainer(session), four * 1.2);

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = document::ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    EXPECT_EQ(other.ListBodies().size(), session.ListBodies().size());
    EXPECT_NEAR(retainer(other), retainer(session), 1.0e-3);
    EXPECT_FALSE(session.SetParameter(baseId, "width", 100.0).ok);
}

} // namespace
