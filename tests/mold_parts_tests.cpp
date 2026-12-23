// Several cavities in a mold, bores for cooling and ejector pins.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/kernel/ejector_pins.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mold_cavities.hpp"
#include "spark3d/kernel/mold_cooling.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <cmath>
#include <gtest/gtest.h>
#include <numbers>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;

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
void ExpectSolid(const Shape& shape) {
    const auto report = KernelAdapter::Validate(shape);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
}
/// A 60 x 40 x 30 box that is open at the bottom, with walls of 3. It parts at z = 0.
Shape Cup() {
    return Cut(Box(60, 40, 30), Box(54, 34, 27, {3, 3, 0}));
}

/// The pieces fill the block around all copies of the part, without sharing space.
void ExpectFills(const CavityMold& mold, double dx, double dy, double dz) {
    std::vector<Shape> pieces{mold.mold.halves.cavity, mold.mold.halves.core};
    for (const auto& slide : mold.mold.slides) {
        pieces.push_back(slide.shape);
    }
    double volume = VolumeOf(mold.parts);
    for (const auto& piece : pieces) {
        ExpectSolid(piece);
        volume += VolumeOf(piece);
    }
    EXPECT_NEAR(volume, dx * dy * dz, 1.0e-6 * dx * dy * dz);
    const auto united = UniteSolids(pieces);
    ASSERT_TRUE(united) << united.error;
    EXPECT_NEAR(VolumeOf(united.value), volume - VolumeOf(mold.parts), 1.0) << "pieces share space";
    const auto box = KernelAdapter::ComputeBoundingBox(united.value);
    ASSERT_TRUE(box);
    EXPECT_NEAR(box.value.SizeX(), dx, 1.0e-3);
    EXPECT_NEAR(box.value.SizeY(), dy, 1.0e-3);
    EXPECT_NEAR(box.value.SizeZ(), dz, 1.0e-3);
    const auto common = KernelAdapter::Boolean(united.value, mold.parts, BooleanOp::Common);
    EXPECT_TRUE(!common || VolumeOf(common.value) < 1.0e-3);
}

TEST(MoldCavitiesTest, CopiesStandInColumnsAndRows) {
    CavityLayout layout{2, 3, 15.0, 90.0, false}; // One gap smaller and one larger than the margins
    const auto mold = SplitMoldForMany(Cup(), {}, {}, layout);
    ASSERT_TRUE(mold) << mold.error;
    EXPECT_EQ(mold.value.cavities, 6);
    ExpectFills(mold.value, 2 * 60 + 15 + 60, 3 * 40 + 2 * 90 + 60, 90);
    EXPECT_EQ(mold.value.mold.halves.partingLines.size(), 6U);
    const auto parts = KernelAdapter::ComputeBoundingBox(mold.value.parts);
    ASSERT_TRUE(parts);
    EXPECT_NEAR(parts.value.min.x, 0.0, 1.0e-3) << "the first one is where the part is";
    EXPECT_NEAR(parts.value.max.y, 40 + 2 * 130, 1.0e-3);
}

TEST(MoldCavitiesTest, WorksAlongEveryAxis) {
    for (const Vec3 pull : {Vec3{1, 0, 0}, Vec3{0, -1, 0}, Vec3{0, 0, -1}}) {
        MoldSpec spec;
        spec.pull = pull;
        spec.shrinkage = 1.0;
        const auto mold = SplitMoldForMany(Box(50, 40, 30), spec, {}, {2, 1, 20.0, 20.0, true});
        ASSERT_TRUE(mold) << mold.error;
        const double gap = 20.0;
        const bool alongX = pull.x == 0.0;
        ExpectFills(mold.value, 50.5 * (alongX ? 2 : 1) + 60 + (alongX ? gap : 0), 40.4 * (alongX ? 1 : 2) + 60 + (alongX ? 0 : gap), 30.3 + 60);
    }
}

TEST(MoldCavitiesTest, SlidesLeaveAtTheOutside) {
    const Shape part = Cut(Cup(), Made(KernelAdapter::MakeCylinder(4, 10, {{-5, 20, 15}, {1, 0, 0}})));
    int left = -1;
    for (const auto& face : KernelAdapter::EnumerateFaces(part)) {
        if (face.normal.x < -0.99 && std::abs(face.centroid.x) < 0.5) {
            left = face.index;
        }
    }
    const SlideSpec slide{{left}, 5.0};
    const auto turned = SplitMoldForMany(part, {}, slide, {2, 2, 20.0, 20.0, true});
    ASSERT_TRUE(turned) << turned.error;
    ASSERT_EQ(turned.value.mold.slides.size(), 4U);
    EXPECT_NEAR(turned.value.mold.slides[0].out.x, -1.0, 1.0e-9);
    EXPECT_NEAR(turned.value.mold.slides[1].out.x, 1.0, 1.0e-9);
    ExpectFills(turned.value, 200, 160, 90);
    const auto straight = SplitMoldForMany(part, {}, slide, {2, 1, 20.0, 20.0, false});
    ASSERT_FALSE(straight);
    EXPECT_NE(straight.error.find("next part"), std::string::npos) << straight.error;
    EXPECT_TRUE(SplitMoldForMany(part, {}, slide, {1, 2, 20.0, 20.0, false}));
}

TEST(MoldCavitiesTest, SaysWhatDoesNotWork) {
    const auto error = [](const Shape& part, const Vec3& pull, const CavityLayout& layout) {
        MoldSpec spec;
        spec.pull = pull;
        return SplitMoldForMany(part, spec, {}, layout).error;
    };
    EXPECT_NE(error(Cup(), {0, 0, 1}, {9, 9}).find("1 to 64"), std::string::npos);
    EXPECT_NE(error(Cup(), {0, 0, 1}, {2, 1, 0.0}).find("distance"), std::string::npos);
    EXPECT_NE(error(Box(10, 10, 10), {0, 1, 1}, {2, 1}).find("along X, Y or Z"), std::string::npos);
    const Shape stepped = Cut(Box(60, 40, 30), Box(30, 60, 10, {-1, -10, -1}));
    EXPECT_NE(error(stepped, {0, 0, 1}, {2, 1}).find("flat"), std::string::npos) << error(stepped, {0, 0, 1}, {2, 1});
}

TEST(MoldCavitiesTest, OneRunnerFillsBothParts) {
    const auto mold = SplitMoldForMany(Cup(), {}, {}, {1, 2, 20.0, 30.0, false});
    ASSERT_TRUE(mold) << mold.error;
    RunnerSpec runner; // From the sprue beside both parts to the middle between them, and to each part
    runner.lines = {{{75, 55, 0}, {30, 55, 0}}, {{30, 55, 0}, {30, 40, 0}}, {{30, 55, 0}, {30, 70, 0}}};
    const auto cut = CutRunner(mold.value.mold, mold.value.parts, {0, 0, 1}, runner);
    ASSERT_TRUE(cut) << cut.error;
    ExpectSolid(cut.value.halves.cavity);
    ExpectSolid(cut.value.halves.core);
}

class MoldPiecesTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto halves = SplitMold(Cup(), {});
        ASSERT_TRUE(halves) << halves.error;
        cavity = halves.value.cavity;
        core = halves.value.core;
    }
    static Shape Drill(const Shape& piece, const CoolingSpec& spec) {
        const auto bores = PlanCooling(piece, spec);
        EXPECT_TRUE(bores) << bores.error;
        return bores ? Made(KernelAdapter::MakeHoles(piece, CoolingHoles(bores.value, spec))) : piece;
    }
    Shape cavity;
    Shape core;
};

TEST_F(MoldPiecesTest, BoresRunBehindThePart) {
    CoolingSpec spec;
    spec.count = 3;
    const auto bores = PlanCooling(cavity, [&] { auto s = spec; s.pull = {0, 0, -1}; return s; }());
    ASSERT_TRUE(bores) << bores.error;
    ASSERT_EQ(bores.value.size(), 3U);
    for (const auto& bore : bores.value) {
        EXPECT_NEAR(bore.from.z, 30 + 10 + 4, 1.0e-6) << "10 of steel above the part";
        EXPECT_NEAR(bore.to.x - bore.from.x, 120, 1.0e-6);
        EXPECT_TRUE(bore.through);
    }
    EXPECT_NEAR(bores.value[1].from.y, 20.0, 1.0e-3);
    EXPECT_NEAR(bores.value[2].from.y - bores.value[0].from.y, 40.0 * 2 / 3, 1.0e-3);

    spec.along = {0, 1, 0};
    const Shape drilled = Drill(core, spec);
    ExpectSolid(drilled);
    EXPECT_NEAR(VolumeOf(core) - VolumeOf(drilled), 3 * kPi * 16 * 100, 1.0);
    spec.fittingDiameter = 11.8;
    spec.fittingDepth = 15.0;
    const Shape tapped = Drill(core, spec);
    EXPECT_NEAR(VolumeOf(drilled) - VolumeOf(tapped), 6 * 0.25 * kPi * (11.8 * 11.8 - 64) * 15, 1.0);
}

TEST_F(MoldPiecesTest, BoresKeepClearOfTheSprue) {
    const Shape sprue = Made(KernelAdapter::MakeCylinder(4, 40, {{30, 20, 29}, {0, 0, 1}}));
    CoolingSpec spec;
    spec.pull = {0, 0, -1};
    spec.count = 1; // Would run through the middle
    const auto bores = PlanCooling(Cut(cavity, sprue), spec);
    ASSERT_TRUE(bores) << bores.error;
    EXPECT_GE(std::abs(bores.value[0].from.y - 20.0), 4 + 4 + 3 - 1.0e-6);
}

TEST_F(MoldPiecesTest, DrawnBoresCanEndInside) {
    CoolingSpec spec;
    spec.lines = {{{-40, 20, -15}, {30, 20, -15}}, {{30, 80, -15}, {30, 20, -15}}};
    const Shape drilled = Drill(core, spec);
    ExpectSolid(drilled);
    const double removed = VolumeOf(core) - VolumeOf(drilled);
    EXPECT_GT(removed, kPi * 16 * (60 + 50 - 8));
    EXPECT_LT(removed, kPi * 16 * (60 + 50));

    const auto error = [&](const std::vector<std::pair<Vec3, Vec3>>& lines) {
        spec.lines = lines;
        return PlanCooling(core, spec).error;
    };
    EXPECT_NE(error({{{0, 0, -15}, {20, 0, -15}}}).find("outside"), std::string::npos);
    EXPECT_NE(error({{{-40, 20, -8}, {30, 20, -8}}}).find("only 4 mm of steel"), std::string::npos) << error({{{-40, 20, -8}, {30, 20, -8}}});
    EXPECT_NE(error({{{-40, 20, 100}, {30, 20, 100}}}).find("beside"), std::string::npos);
    EXPECT_NE(error({{{-40, 20, -15}, {130, 20, -15}}, {{-40, 26, -15}, {130, 26, -15}}}).find("nearly touch"), std::string::npos);
}

TEST_F(MoldPiecesTest, SaysWhenThereIsNoRoomForBores) {
    CoolingSpec spec;
    spec.wall = 25.0;
    EXPECT_NE(PlanCooling(core, spec).error.find("6 mm more steel"), std::string::npos) << PlanCooling(core, spec).error;
    spec.wall = 10.0;
    spec.count = 6;
    EXPECT_NE(PlanCooling(core, spec).error.find("no room"), std::string::npos);
    spec.along = {0, 0, 1};
    EXPECT_FALSE(PlanCooling(core, spec));
}

TEST_F(MoldPiecesTest, PinsEndFlushWithTheCore) {
    EjectorSpec spec;
    spec.places = {{10, 10, 0}, {50, 30, 99}};
    const auto pins = MakeEjectorPins(core, spec);
    ASSERT_TRUE(pins) << pins.error;
    ASSERT_EQ(pins.value.pins.size(), 2U);
    const Shape drilled = Made(KernelAdapter::MakeHoles(core, pins.value.holes));
    ExpectSolid(drilled);
    for (const auto& pin : pins.value.pins) {
        ExpectSolid(pin);
        const auto bounds = KernelAdapter::ComputeBoundingBox(pin);
        ASSERT_TRUE(bounds);
        EXPECT_NEAR(bounds.value.max.z, 27.0, 1.0e-3) << "the ceiling of the cup";
        EXPECT_NEAR(bounds.value.min.z, -30.0 - 40.0, 1.0e-3);
        const auto overlap = KernelAdapter::SolidsOverlap(pin, drilled);
        EXPECT_TRUE(overlap && !overlap.value);
    }
    EXPECT_NEAR(pins.value.lengths[0], 97.0, 1.0e-3);
    EXPECT_NEAR(VolumeOf(pins.value.pins[0]), kPi * (4 * 97 + (16 - 4) * 3), 0.1);
    EXPECT_NEAR(VolumeOf(core) - VolumeOf(drilled), 2 * kPi * (4 * 15 + 2.25 * 2.25 * 42), 0.1);

    const auto error = [&](const std::vector<Vec3>& places) {
        spec.places = places;
        return MakeEjectorPins(core, spec).error;
    };
    EXPECT_NE(error({{200, 0, 0}}).find("not on the core"), std::string::npos);
    EXPECT_NE(error({{10, 10, 0}, {15, 10, 0}}).find("too close"), std::string::npos);
    spec.diameter = 4.7;
    EXPECT_NE(error({{10, 10, 0}}).find("no ejector pin"), std::string::npos);
}

TEST_F(MoldPiecesTest, PinsTakeTheShapeOfARoundCore) {
    const Shape ball = Made(KernelAdapter::MakeSphere(25));
    const auto halves = SplitMold(ball, {});
    ASSERT_TRUE(halves) << halves.error;
    EjectorSpec spec;
    spec.pull = {0, 0, -1}; // The upper half as the core
    spec.places = {{10, 0, 0}};
    const auto pins = MakeEjectorPins(halves.value.cavity, spec);
    ASSERT_TRUE(pins) << pins.error;
    const auto overlap = KernelAdapter::SolidsOverlap(pins.value.pins[0], ball);
    EXPECT_TRUE(overlap && !overlap.value);
    const auto bounds = KernelAdapter::ComputeBoundingBox(pins.value.pins[0]);
    ASSERT_TRUE(bounds);
    EXPECT_NEAR(bounds.value.min.z, std::sqrt(625.0 - 144.0), 0.01);
}

TEST_F(MoldPiecesTest, FindsPlacesUnderThePart) {
    EjectorSpec spec;
    for (const double opened : {0.0, 25.0}) {
        const Shape above = Made(TranslateShape(cavity, {0, 0, opened}));
        const auto places = FindEjectorPlaces(core, above, spec, 4);
        ASSERT_TRUE(places) << places.error;
        ASSERT_EQ(places.value.size(), 4U);
        for (const auto& place : places.value) {
            EXPECT_GT(place.x, 3.0 + 3.4);
            EXPECT_LT(place.x, 57.0 - 3.4);
            EXPECT_GT(place.y, 3.0 + 3.4);
            EXPECT_LT(place.y, 37.0 - 3.4);
        }
        spec.places = places.value;
        EXPECT_TRUE(MakeEjectorPins(core, spec));
    }
    // They keep clear of cooling that is there already.
    CoolingSpec cooling;
    cooling.count = 2;
    const Shape cooled = Drill(core, cooling);
    const auto places = FindEjectorPlaces(cooled, cavity, spec, 4);
    ASSERT_TRUE(places) << places.error;
    spec.places = places.value;
    const auto pins = MakeEjectorPins(cooled, spec);
    EXPECT_TRUE(pins) << pins.error;

    const auto many = FindEjectorPlaces(core, cavity, spec, 100);
    ASSERT_FALSE(many);
    EXPECT_NE(many.error.find("only room for"), std::string::npos) << many.error;
}

TEST_F(MoldPiecesTest, PartsInOneMoldGetTheSamePins) {
    CavityLayout layout;
    layout.columns = 2;
    layout.columnGap = 25.0;
    const auto mold = SplitMoldForMany(Box(60, 40, 30), {}, {}, layout);
    ASSERT_TRUE(mold) << mold.error;
    EjectorSpec spec;
    const auto places = FindEjectorPlaces(mold.value.mold.halves.core, mold.value.mold.halves.cavity, spec, 8);
    ASSERT_TRUE(places) << places.error;
    ASSERT_EQ(places.value.size(), 8U);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_NEAR(std::abs(places.value[i + 4].x - places.value[i].x), 85.0, 0.01);
        EXPECT_NEAR(places.value[i + 4].y, places.value[i].y, 0.01);
        // Four pins stand in the corners.
        EXPECT_TRUE(places.value[i].y < 10.0 || places.value[i].y > 30.0) << places.value[i].y;
    }
}

TEST_F(MoldPiecesTest, ShutOffsGetNoPins) {
    // Only a frame around a large window is left of the plate.
    const Shape frame = Cut(Box(80, 60, 10), Box(50, 30, 20, {15, 15, -5}));
    const auto halves = SplitMold(frame, {});
    ASSERT_TRUE(halves) << halves.error;
    EjectorSpec spec;
    const auto places = FindEjectorPlaces(halves.value.core, halves.value.cavity, spec, 8);
    ASSERT_TRUE(places) << places.error;
    for (const auto& place : places.value) {
        EXPECT_FALSE(place.x > 15 && place.x < 65 && place.y > 15 && place.y < 45) << place.x << ", " << place.y;
    }
}

class MoldStepsTest : public tests::SketchModelTest {
protected:
    /// A block of 60 x 40 x 30 in a mold, and the ID of the cavity. The core has ".core" behind it.
    std::string Mold(const std::unordered_map<std::string, double>& values) {
        const auto block = this->Box(60, 40, 30);
        document::FeatureNode f;
        f.type = document::FeatureType::MoldSplit;
        f.targetBodyId = block;
        for (const auto& [name, value] : values) {
            f.parameters[name] = value;
        }
        return session.GetFeature(Add(f))->outputBodyId;
    }
    double VolumeOfBody(const std::string& id) const {
        for (const auto& body : session.ListBodies()) {
            if (body.id == id) {
                return body.volume;
            }
        }
        return 0.0;
    }
};

TEST_F(MoldStepsTest, AWholeMoldIsBuiltStepByStepAndSaved) {
    const auto cavity = Mold({{"countX", 2}, {"columnGap", 30}, {"wallsToCore", 0}});
    const auto core = cavity + ".core";
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_NEAR(VolumeOfBody(cavity) + VolumeOfBody(core), (2 * 60 + 30 + 60) * 100.0 * 90.0 - 2 * 72000.0, 1.0);

    document::FeatureNode cooling;
    cooling.type = document::FeatureType::MoldCooling;
    cooling.targetBodyId = core;
    cooling.parameters = {{"count", 3}, {"axis2", 0}, {"fitting", 2}};
    const double before = VolumeOfBody(core);
    const auto coolingId = Add(cooling);
    EXPECT_NEAR(before - VolumeOfBody(core), 3 * kPi * 16 * 210 + 6 * 0.25 * kPi * (11.8 * 11.8 - 64) * 15, 2.0);

    document::FeatureNode pins;
    pins.type = document::FeatureType::EjectorPins;
    pins.targetBodyId = core;
    EXPECT_FALSE(session.AddFeature(pins).ok) << "neither the cavity nor a sketch";
    pins.toolBodyId = cavity;
    pins.parameters = {{"count", 6}, {"diameter", 6}};
    const auto pinsId = Add(pins);
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 9U);
    EXPECT_EQ(bodies[3].name, "Ejector pin 6 x 70") << "30 of the core and 40 behind it";

    // The number of pins can change, and the bodies with it.
    ASSERT_TRUE(session.SetParameter(pinsId, "count", 4.0).ok);
    EXPECT_EQ(session.ListBodies().size(), 7U);
    ASSERT_TRUE(session.SetParameter(coolingId, "count", 2.0).ok);
    EXPECT_EQ(session.ListBodies().size(), 7U);

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = document::ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    ASSERT_EQ(other.ListBodies().size(), 7U);
    for (std::size_t i = 0; i < 7; ++i) {
        EXPECT_NEAR(other.ListBodies()[i].volume, session.ListBodies()[i].volume, 1.0e-3);
    }
}

TEST_F(MoldStepsTest, SketchesSayWhereBoresAndPinsGo) {
    const auto cavity = Mold({});
    const auto core = cavity + ".core";
    document::FeatureNode pins;
    pins.type = document::FeatureType::EjectorPins;
    pins.targetBodyId = core;
    pins.referenceFeatureId = Sketch(tests::Drawing().Circle({10, 10}, 2.0).Circle({50, 30}, 2.0));
    Add(pins);
    EXPECT_EQ(session.ListBodies().size(), 5U);
    document::FeatureNode bores;
    bores.type = document::FeatureType::MoldCooling;
    bores.targetBodyId = core;
    bores.referenceFeatureId = Sketch(tests::Drawing().Chain({{-30, 20}, {90, 20}}, false));
    const auto refused = session.AddFeature(bores);
    EXPECT_FALSE(refused.ok) << "the sketch lies where the halves meet";
    bores.referenceFeatureId = pins.referenceFeatureId;
    EXPECT_NE(session.AddFeature(bores).error.find("only have lines"), std::string::npos);
}

} // namespace
