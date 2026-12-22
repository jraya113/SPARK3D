#include "sketch_model_fixture.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mold_slides.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <cmath>
#include <gtest/gtest.h>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::kernel;

Shape Made(const Result<Shape>& result) {
    EXPECT_TRUE(result) << result.error;
    return result.value;
}
Shape Box(double dx, double dy, double dz, const Vec3& at = {}) {
    return Made(KernelAdapter::MakeBox(dx, dy, dz, at));
}
Shape Cut(const Shape& a, const Shape& b) {
    return Made(KernelAdapter::Boolean(a, b, BooleanOp::Cut));
}
double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
bool Overlap(const Shape& a, const Shape& b) {
    const auto overlap = KernelAdapter::SolidsOverlap(a, b);
    EXPECT_TRUE(overlap) << overlap.error;
    return !overlap || overlap.value;
}

/// A 60 x 40 x 30 box that is open at the bottom, with walls of 3.
Shape Cup() {
    return Cut(Box(60, 40, 30), Box(54, 34, 27, {3, 3, 0}));
}

/// The flat face with the most area that looks along `normal` at this position on its axis.
int FaceAt(const Shape& shape, const Vec3& normal, double position) {
    int best = -1;
    double area = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        const auto dot = [&](const Vec3& v) { return v.x * normal.x + v.y * normal.y + v.z * normal.z; };
        if (face.surfaceType == FaceSurfaceType::Plane && dot(face.normal) > 0.99 &&
            std::abs(dot(face.centroid) - position) < 0.5 && face.area > area) {
            best = face.index;
            area = face.area;
        }
    }
    EXPECT_GE(best, 0);
    return best;
}

/// Checks what must hold for every mold with slides: sound pieces that fill the block around the part
/// without sharing space, slides that leave sideways, and halves that open after that.
void ExpectOpens(const SlideMold& mold, const Shape& part) {
    const std::vector<Shape> halves{mold.halves.cavity, mold.halves.core};
    std::vector<Shape> all = halves;
    for (const auto& slide : mold.slides) {
        all.push_back(slide.shape);
    }
    double volume = 0.0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto report = KernelAdapter::Validate(all[i]);
        EXPECT_TRUE(report.isValid) << report.message;
        EXPECT_EQ(report.solidCount, 1);
        EXPECT_FALSE(Overlap(all[i], part)) << i;
        for (std::size_t k = 0; k < i; ++k) {
            EXPECT_FALSE(Overlap(all[i], all[k])) << i << " and " << k;
        }
        volume += VolumeOf(all[i]);
    }
    const auto box = KernelAdapter::ComputeBoundingBox(Made(MakeCompound(all)));
    ASSERT_TRUE(box) << box.error;
    const double block = box.value.SizeX() * box.value.SizeY() * box.value.SizeZ();
    EXPECT_NEAR(volume + VolumeOf(part), block, 1.0e-5 * block);
    for (const auto& slide : mold.slides) {
        for (const double way : {0.5, 5.0, 60.0}) {
            const auto moved = Made(TranslateShape(slide.shape, {slide.out.x * way, slide.out.y * way, slide.out.z * way}));
            EXPECT_FALSE(Overlap(moved, part)) << way;
            EXPECT_FALSE(Overlap(moved, halves[0])) << way;
            EXPECT_FALSE(Overlap(moved, halves[1])) << way;
        }
    }
    for (const double way : {0.5, 12.0}) {
        EXPECT_FALSE(Overlap(Made(TranslateShape(halves[0], {0, 0, way})), part));
        EXPECT_FALSE(Overlap(Made(TranslateShape(halves[1], {0, 0, -way})), part));
    }
}

TEST(MoldSlidesTest, HoleInAWallGetsASlide) {
    const Shape part = Cut(Cup(), Made(KernelAdapter::MakeCylinder(4, 10, {{55, 20, 15}, {1, 0, 0}})));
    EXPECT_FALSE(SplitMold(part, {}));
    const auto mold = SplitMoldWithSlides(part, {}, {{FaceAt(part, {1, 0, 0}, 60)}, 5.0});
    ASSERT_TRUE(mold) << mold.error;
    ASSERT_EQ(mold.value.slides.size(), 1U);
    EXPECT_NEAR(mold.value.slides[0].out.x, 1.0, 1.0e-9);
    const double pin = std::numbers::pi * 16.0 * 3.0;
    EXPECT_NEAR(VolumeOf(mold.value.slides[0].shape), 18.0 * 18.0 * 30.0 + pin, 0.1);
    ExpectOpens(mold.value, part);
}

TEST(MoldSlidesTest, PocketsAndSeveralSidesWork) {
    Shape part = Cut(Box(60, 40, 30), Box(20, 5, 8, {10, 0, 6}));             // A pocket in the front
    part = Cut(part, Box(6, 5, 6, {40, 0, 8}));                              // Another one beside it
    part = Cut(part, Made(KernelAdapter::MakeCylinder(3, 12, {{0, 20, 15}, {1, 0, 0}}))); // A blind hole at the left
    const auto mold =
        SplitMoldWithSlides(part, {}, {{FaceAt(part, {0, -1, 0}, 0), FaceAt(part, {-1, 0, 0}, 0)}, 3.0});
    ASSERT_TRUE(mold) << mold.error;
    ASSERT_EQ(mold.value.slides.size(), 2U);
    EXPECT_NEAR(mold.value.slides[0].out.y, -1.0, 1.0e-9);
    EXPECT_NEAR(mold.value.slides[1].out.x, -1.0, 1.0e-9);
    ExpectOpens(mold.value, part);
}

TEST(MoldSlidesTest, HoleThroughABlockNeedsOneSlide) {
    const Shape part = Cut(Box(40, 30, 20), Made(KernelAdapter::MakeCylinder(4, 60, {{-10, 15, 10}, {1, 0, 0}})));
    const int right = FaceAt(part, {1, 0, 0}, 40);
    const auto mold = SplitMoldWithSlides(part, {}, {{right}, 4.0});
    ASSERT_TRUE(mold) << mold.error;
    ExpectOpens(mold.value, part);
    const auto twice = SplitMoldWithSlides(part, {}, {{right, FaceAt(part, {-1, 0, 0}, 0)}, 4.0});
    ASSERT_FALSE(twice);
    EXPECT_NE(twice.error.find("one side"), std::string::npos) << twice.error;
}

TEST(MoldSlidesTest, WallsWithDraftWork) {
    DraftSpec draft;
    draft.angleDegrees = 2.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(Box(60, 40, 30))) {
        if (std::abs(face.normal.z) < 0.5) {
            draft.faceIndices.push_back(face.index);
        }
    }
    const Shape outside = Made(KernelAdapter::ApplyDraft(Box(60, 40, 30), draft));
    const Shape inside = Made(KernelAdapter::ApplyDraft(Box(54, 34, 27, {3, 3, 0}), draft));
    const Shape part =
        Cut(Cut(outside, inside), Made(KernelAdapter::MakeCylinder(4, 20, {{50, 20, 15}, {1, 0, 0}})));
    const auto mold = SplitMoldWithSlides(part, {}, {{FaceAt(part, {1, 0, 0}, 59.4)}, 5.0});
    ASSERT_TRUE(mold) << mold.error;
    EXPECT_NEAR(mold.value.slides[0].out.x, 1.0, 1.0e-9);
    ExpectOpens(mold.value, part);
}

TEST(MoldSlidesTest, ShrinkageAlsoMakesTheSlidesLarger) {
    const Shape part = Cut(Cup(), Made(KernelAdapter::MakeCylinder(4, 10, {{55, 20, 15}, {1, 0, 0}})));
    MoldSpec spec;
    spec.shrinkage = 2.0;
    const auto mold = SplitMoldWithSlides(part, spec, {{FaceAt(part, {1, 0, 0}, 60)}, 5.0});
    ASSERT_TRUE(mold) << mold.error;
    ExpectOpens(mold.value, Made(ScaleShape(part, {}, 1.02)));
}

TEST(MoldSlidesTest, SaysWhyThereIsNoSlide) {
    const auto fails = [](const Shape& part, int face, const char* word) {
        const auto mold = SplitMoldWithSlides(part, {}, {{face}, 5.0});
        ASSERT_FALSE(mold);
        EXPECT_NE(mold.error.find(word), std::string::npos) << mold.error;
    };
    fails(Cup(), FaceAt(Cup(), {1, 0, 0}, 60), "no opening");
    const Shape top = Cut(Cup(), Made(KernelAdapter::MakeCylinder(4, 10, {{20, 20, 25}, {0, 0, 1}})));
    fails(top, FaceAt(top, {0, 0, 1}, 30), "side of the part");
    // Wider behind the opening
    Shape hook = Cut(Box(60, 40, 30), Box(10, 5, 8, {10, 0, 6}));
    hook = Cut(hook, Box(20, 5, 8, {5, 5, 6}));
    fails(hook, FaceAt(hook, {0, -1, 0}, 0), "");
    // At an angle
    const Shape slanted = Cut(Box(60, 40, 30), Made(KernelAdapter::MakeCylinder(3, 40, {{20, -5, 15}, {0.5, 1, 0}})));
    fails(slanted, FaceAt(slanted, {0, -1, 0}, 0), "angle");
}

class RunnerTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto halves = SplitMold(part, {});
        ASSERT_TRUE(halves) << halves.error;
        mold.halves = halves.value;
    }
    void ExpectFailure(const RunnerSpec& spec, const char* word) const {
        const auto result = CutRunner(mold, part, {0, 0, 1}, spec);
        ASSERT_FALSE(result);
        EXPECT_NE(result.error.find(word), std::string::npos) << result.error;
    }
    Shape part = Cup(); // Parts at z = 0
    SlideMold mold;
};

TEST_F(RunnerTest, GoesFromTheSprueToTheGate) {
    RunnerSpec spec;
    spec.lines = {{{80, 20, 0}, {60, 20, 0}}};
    const auto cut = CutRunner(mold, part, {0, 0, 1}, spec);
    ASSERT_TRUE(cut) << cut.error;
    const auto& halves = cut.value.halves;
    for (const Shape& half : {halves.cavity, halves.core}) {
        const auto report = KernelAdapter::Validate(half);
        EXPECT_TRUE(report.isValid) << report.message;
        EXPECT_EQ(report.solidCount, 1);
    }
    // Half of the runner, half of the ball at its end and half of the gate
    const double half = 0.5 * std::numbers::pi * 9.0 * 18.0 + std::numbers::pi * 27.0 / 3.0 +
                        0.5 * std::numbers::pi * 0.5625 * 2.0;
    EXPECT_NEAR(VolumeOf(mold.halves.core) - VolumeOf(halves.core), half, 0.01 * half);
    // The sprue goes through the cavity half only: 60 mm high and 4 mm wide at the outside.
    EXPECT_GT(VolumeOf(mold.halves.cavity) - VolumeOf(halves.cavity), half + std::numbers::pi * 4.0 * 50.0);
    const auto channel = Made(KernelAdapter::MakeCylinder(1.9, 58, {{80, 20, 1}, {0, 0, 1}}));
    EXPECT_FALSE(Overlap(channel, halves.cavity));
    const auto gate = Made(KernelAdapter::MakeCylinder(0.7, 15, {{60, 20, 0}, {1, 0, 0}}));
    EXPECT_FALSE(Overlap(gate, halves.cavity));
    EXPECT_FALSE(Overlap(gate, halves.core));
}

TEST_F(RunnerTest, BranchesToSeveralGates) {
    RunnerSpec spec;
    spec.lines = {{{80, 20, 0}, {74, 20, 0}}, {{74, 20, 0}, {74, 10, 0}}, {{74, 10, 0}, {60, 10, 0}},
                  {{74, 20, 0}, {74, 30, 0}}, {{74, 30, 0}, {60, 30, 0}}};
    const auto cut = CutRunner(mold, part, {0, 0, 1}, spec);
    ASSERT_TRUE(cut) << cut.error;
    for (const double y : {10.0, 30.0}) {
        const auto gate = Made(KernelAdapter::MakeCylinder(0.7, 10, {{60, y, 0}, {1, 0, 0}}));
        EXPECT_FALSE(Overlap(gate, cut.value.halves.core)) << y;
    }
}

TEST_F(RunnerTest, SaysWhatIsWrong) {
    RunnerSpec spec;
    ExpectFailure(spec, "sketch");
    spec.lines = {{{80, 20, 0}, {70, 20, 0}}};
    ExpectFailure(spec, "one end"); // Neither end is on the part, see below.
    spec.lines = {{{80, 20, 10}, {60, 20, 10}}};
    ExpectFailure(spec, "parting line");
    spec.lines = {{{89, 20, 0}, {60, 20, 0}}};
    ExpectFailure(spec, "side of the block");
    spec.lines = {{{62, 20, 0}, {60, 20, 0}}};
    ExpectFailure(spec, "short");
    spec.lines = {{{80, 20, 0}, {60, 20, 0}}};
    spec.gateDiameter = 7.0;
    ExpectFailure(spec, "wider");
}

class MoldFeatureTest : public spark3d::tests::SketchModelTest {};

TEST_F(MoldFeatureTest, HasSlidesAndARunnerThatMoveApart) {
    namespace document = spark3d::document;
    const auto block = this->Box(60, 40, 30);
    const auto pin = this->Box(20, 5, 8, {10, 0, 6});
    document::FeatureNode cut;
    cut.type = document::FeatureType::CombineBodies;
    cut.targetBodyId = block;
    cut.toolBodyIds = {pin};
    cut.booleanOp = BooleanOp::Cut;
    Add(cut);
    const auto lines = Sketch(spark3d::tests::Drawing().Chain({{80, 20}, {60, 20}}, false));

    document::FeatureNode f;
    f.type = document::FeatureType::MoldSplit;
    f.targetBodyId = block;
    f.targetFaceIds = {FaceWhere(block, [](const FaceInfo& face) { return face.normal.y < -0.9 && face.centroid.y < 0.1; })};
    f.referenceFeatureIds = {lines};
    f.parameters = {{"shrinkage", 1.0}};
    const auto id = Add(f);
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 4U);
    EXPECT_EQ(bodies[3].name, "Slide 1");
    double steel = 0.0;
    for (std::size_t i = 1; i < 4; ++i) {
        steel += bodies[i].volume;
    }

    ASSERT_TRUE(session.SetParameter(id, "opening", 100.0).ok);
    const auto apart = session.ListBodies();
    EXPECT_NEAR(apart[3].bounds.max.y, bodies[3].bounds.max.y - 50.0, 1.0e-3);
    EXPECT_NEAR(apart[1].bounds.max.z, bodies[1].bounds.max.z + 50.0, 1.0e-3);

    // Without the runner there is more steel.
    auto plain = *session.GetFeature(id);
    plain.referenceFeatureIds.clear();
    ASSERT_TRUE(session.UpdateFeature(plain).ok);
    double more = 0.0;
    for (std::size_t i = 1; i < 4; ++i) {
        more += session.ListBodies()[i].volume;
    }
    EXPECT_GT(more, steel + 1000.0);
}

} // namespace
