// Unfold and refold, punches, contour rolls and lofted flanges.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace spark3d::sheetmetal;
using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Plane3;
using spark3d::kernel::ProfileCurve;
using spark3d::kernel::Shape;
using spark3d::kernel::SketchCurveKind;
using spark3d::kernel::Vec2;
using spark3d::kernel::Vec3;

namespace {

constexpr double kT = 2.0;
constexpr double kPi = std::numbers::pi;

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

void ExpectOneSolid(const Shape& shape) {
    const auto report = KernelAdapter::Validate(shape);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
}

int EdgeAt(const Shape& shape, const Vec3& middle) {
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        if (std::hypot(edge.midpoint.x - middle.x, edge.midpoint.y - middle.y, edge.midpoint.z - middle.z) < 0.01) {
            return edge.index;
        }
    }
    ADD_FAILURE() << "No edge there";
    return -1;
}

/// The largest flat face with this normal.
int FlatFace(const Shape& shape, const Vec3& normal) {
    int best = -1;
    double area = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        const double along = face.normal.x * normal.x + face.normal.y * normal.y + face.normal.z * normal.z;
        if (face.surfaceType == spark3d::kernel::FaceSurfaceType::Plane && along > 0.999 && face.area > area) {
            area = face.area;
            best = face.index;
        }
    }
    return best;
}

std::vector<int> RoundFaces(const Shape& shape) {
    std::vector<int> faces;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (face.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder) {
            faces.push_back(face.index);
        }
    }
    return faces;
}

/// A plate of 100 by 50 mm with walls at x = 100 and x = 0.
Shape Channel() {
    Shape sheet = KernelAdapter::MakeBox(100.0, 50.0, kT).value;
    for (const double x : {100.0, 0.0}) {
        EdgeFoldSpec spec;
        spec.edges = {EdgeAt(sheet, {x, 25.0, kT})};
        spec.steps = {SheetMetalEngine::FlangeStep(25.0, 90.0, 2.0, kT).value};
        const auto fold = SheetMetalEngine::FoldAtEdges(sheet, spec, SheetMetalRule{});
        EXPECT_TRUE(fold.ok) << fold.error;
        sheet = KernelAdapter::Boolean(sheet, fold.value.added, BooleanOp::Fuse).value;
    }
    ExpectOneSolid(sheet);
    return sheet;
}

UnfoldOptions Staying(const Shape& sheet) {
    UnfoldOptions options;
    options.kFactor = 0.44;
    options.stationaryFace = FlatFace(sheet, {0.0, 0.0, 1.0});
    return options;
}

const double kAllowance = 0.5 * kPi * (2.0 + 0.44 * kT);

Shape CutHole(const Shape& sheet, const Vec3& at, double diameter) {
    const auto tool = spark3d::kernel::TranslateShape(KernelAdapter::MakeCylinder(0.5 * diameter, 40.0).value,
                                                      {at.x, at.y, at.z - 20.0});
    return KernelAdapter::Boolean(sheet, tool.value, BooleanOp::Cut).value;
}

ProfileCurve Line(Vec2 a, Vec2 b) {
    ProfileCurve curve;
    curve.points = {a, b};
    return curve;
}

ProfileCurve Circle(Vec2 center, double radius) {
    ProfileCurve curve;
    curve.kind = SketchCurveKind::Circle;
    curve.points = {center};
    curve.radius = radius;
    return curve;
}

std::vector<ProfileCurve> Rectangle(double length, double width) {
    const double u = 0.5 * length;
    const double v = 0.5 * width;
    return {Line({-u, -v}, {u, -v}), Line({u, -v}, {u, v}), Line({u, v}, {-u, v}), Line({-u, v}, {-u, -v})};
}

double FlatArea(const FlatPattern& flat) {
    return flat.areaMm2;
}

spark3d::kernel::Result<FlatPattern> Pattern(const Shape& sheet) {
    UnfoldOptions options;
    options.kFactor = 0.5;
    const auto development = SheetMetalEngine::Develop(sheet, options);
    return development ? SheetMetalEngine::MakeFlatPattern(development.value)
                       : spark3d::kernel::Result<FlatPattern>::Failure(development.error);
}

} // namespace

TEST(SheetMetalShapeTest, UnfoldAndRefoldBringTheSheetBack) {
    const Shape sheet = Channel();
    const auto flat = SheetMetalEngine::Unfold(sheet, Staying(sheet), {});
    ASSERT_TRUE(flat.ok) << flat.error;
    ExpectOneSolid(flat.value.sheet.shape);
    const auto box = KernelAdapter::ComputeBoundingBox(flat.value.sheet.shape).value;
    EXPECT_NEAR(box.SizeZ(), kT, 1.0e-4);
    EXPECT_NEAR(box.SizeX(), 100.0 + 2.0 * (kAllowance + 21.0), 1.0e-3);

    const auto folded = SheetMetalEngine::Refold(flat.value.sheet.shape, flat.value.bends);
    ASSERT_TRUE(folded.ok) << folded.error;
    ExpectOneSolid(folded.value.shape);
    EXPECT_NEAR(Volume(folded.value.shape), Volume(sheet), 1.0e-3);
    const auto common = KernelAdapter::Boolean(folded.value.shape, sheet, BooleanOp::Common);
    EXPECT_NEAR(Volume(common.value), Volume(sheet), 1.0e-2) << "every wall is back in its place";
}

TEST(SheetMetalShapeTest, AHoleCutAcrossAnUnfoldedBendFoldsWithIt) {
    const Shape sheet = Channel();
    const auto flat = SheetMetalEngine::Unfold(sheet, Staying(sheet), {});
    ASSERT_TRUE(flat.ok) << flat.error;
    const Shape pierced = CutHole(flat.value.sheet.shape, {100.0 + 0.5 * kAllowance, 25.0, 0.0}, 12.0);
    const auto folded = SheetMetalEngine::Refold(pierced, flat.value.bends);
    ASSERT_TRUE(folded.ok) << folded.error;
    ExpectOneSolid(folded.value.shape);
    const auto box = KernelAdapter::ComputeBoundingBox(folded.value.shape).value;
    EXPECT_NEAR(box.SizeX(), 108.0, 0.01);

    const auto again = SheetMetalEngine::Unfold(folded.value.shape, Staying(folded.value.shape), {});
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_NEAR(Volume(again.value.sheet.shape), Volume(pierced), 0.05 * 36.0 * kPi * kT);
}

TEST(SheetMetalShapeTest, OneBendCanBeUnfoldedAloneAndTheNextOneLater) {
    const Shape sheet = Channel();
    const auto rounds = RoundFaces(sheet);
    ASSERT_EQ(rounds.size(), 4U);
    int right = -1;
    int left = -1;
    for (const auto& face : KernelAdapter::EnumerateFaces(sheet)) {
        if (face.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder) {
            (face.centroid.x > 50.0 ? right : left) = face.index;
        }
    }
    const auto first = SheetMetalEngine::Unfold(sheet, Staying(sheet), {right});
    ASSERT_TRUE(first.ok) << first.error;
    auto box = KernelAdapter::ComputeBoundingBox(first.value.sheet.shape).value;
    EXPECT_NEAR(box.SizeX(), 104.0 + kAllowance + 21.0, 1.0e-3);
    EXPECT_NEAR(box.SizeZ(), 25.0, 1.0e-3);
    const auto& went = first.value.sheet.history.faces[static_cast<std::size_t>(left)];
    ASSERT_EQ(went.size(), 1U) << "the other bend is still known";

    const Shape half = first.value.sheet.shape;
    const auto second = SheetMetalEngine::Unfold(half, Staying(half), {went[0]}, first.value.bends);
    ASSERT_TRUE(second.ok) << second.error;
    const auto folded = SheetMetalEngine::Refold(second.value.sheet.shape, second.value.bends);
    ASSERT_TRUE(folded.ok) << folded.error;
    const auto common = KernelAdapter::Boolean(folded.value.shape, sheet, BooleanOp::Common);
    EXPECT_NEAR(Volume(common.value), Volume(sheet), 1.0e-2);
}

TEST(SheetMetalShapeTest, UnfoldExplainsWhatIsWrong) {
    const Shape sheet = Channel();
    EXPECT_NE(SheetMetalEngine::Unfold(sheet, Staying(sheet), {FlatFace(sheet, {0.0, 0.0, 1.0})}).error.find("round"),
              std::string::npos);
    const Shape plate = KernelAdapter::MakeBox(50.0, 50.0, kT).value;
    EXPECT_NE(SheetMetalEngine::Unfold(plate, {}, {}).error.find("no bends"), std::string::npos);
    EXPECT_NE(SheetMetalEngine::Refold(plate, {}).error.find("Unfold it first"), std::string::npos);
}

TEST(SheetMetalShapeTest, PunchesCutTheirOutlineAtEveryPoint) {
    const Shape plate = KernelAdapter::MakeBox(100.0, 50.0, kT).value;
    PunchSpec spec;
    spec.face = FlatFace(plate, {0.0, 0.0, 1.0});
    spec.places = {{20.0, 25.0, kT}, {60.0, 25.0, kT}};
    spec.lengthMm = 12.0;
    spec.widthMm = 6.0;
    const auto removed = [&](PunchKind kind) {
        spec.kind = kind;
        const auto punch = SheetMetalEngine::Punch(plate, spec);
        EXPECT_TRUE(punch.ok) << punch.error;
        return punch ? Volume(punch.value.removed) : 0.0;
    };
    EXPECT_NEAR(removed(PunchKind::Round), 2.0 * 36.0 * kPi * kT, 1.0e-3);
    EXPECT_NEAR(removed(PunchKind::Rectangle), 2.0 * 72.0 * kT, 1.0e-3);
    EXPECT_NEAR(removed(PunchKind::Slot), 2.0 * (36.0 + 9.0 * kPi) * kT, 1.0e-3);
}

TEST(SheetMetalShapeTest, ADimpleRaisesTheSheet) {
    const Shape plate = KernelAdapter::MakeBox(100.0, 50.0, kT).value;
    PunchSpec spec;
    spec.kind = PunchKind::Dimple;
    spec.face = FlatFace(plate, {0.0, 0.0, 1.0});
    spec.places = {{50.0, 25.0, kT}};
    spec.lengthMm = 20.0;
    spec.heightMm = 3.0;
    for (const bool down : {false, true}) {
        spec.down = down;
        const auto punch = SheetMetalEngine::Punch(plate, spec);
        ASSERT_TRUE(punch.ok) << punch.error;
        const Shape rest = KernelAdapter::Boolean(plate, punch.value.removed, BooleanOp::Cut).value;
        const auto joined = KernelAdapter::Boolean(rest, punch.value.added, BooleanOp::Fuse);
        ASSERT_TRUE(joined.ok) << joined.error;
        ExpectOneSolid(joined.value);
        const auto box = KernelAdapter::ComputeBoundingBox(joined.value).value;
        EXPECT_NEAR(down ? box.min.z : box.max.z, down ? -3.0 : kT + 3.0, 1.0e-3);
        EXPECT_NEAR(down ? box.max.z : box.min.z, down ? kT : 0.0, 1.0e-3);
    }
}

TEST(SheetMetalShapeTest, PunchesExplainWhatIsWrong) {
    const Shape plate = KernelAdapter::MakeBox(100.0, 50.0, kT).value;
    PunchSpec spec;
    spec.face = FlatFace(plate, {0.0, 0.0, 1.0});
    EXPECT_NE(SheetMetalEngine::Punch(plate, spec).error.find("no points"), std::string::npos);
    spec.places = {{2.0, 25.0, kT}};
    EXPECT_NE(SheetMetalEngine::Punch(plate, spec).error.find("border"), std::string::npos);
    spec.places = {{120.0, 25.0, kT}};
    EXPECT_NE(SheetMetalEngine::Punch(plate, spec).error.find("does not lie"), std::string::npos);
    spec.places = {{50.0, 25.0, kT}, {55.0, 25.0, kT}};
    EXPECT_NE(SheetMetalEngine::Punch(plate, spec).error.find("overlap"), std::string::npos);
}

TEST(SheetMetalShapeTest, ContourRollTurnsASectionAroundAnAxis) {
    RollFlangeSpec spec;
    spec.axis = {{0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    spec.side = SheetSide::Right;
    const Plane3 plane{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    // A line beside the axis gives a rolled sheet that unfolds.
    const auto half = SheetMetalEngine::MakeContourRoll({Line({20.0, 0.0}, {20.0, 40.0})}, plane, spec);
    ASSERT_TRUE(half.ok) << half.error;
    ExpectOneSolid(half.value);
    EXPECT_NEAR(Volume(half.value), 0.5 * kPi * (22.0 * 22.0 - 400.0) * 40.0, 1.0e-2);
    const auto flat = Pattern(half.value);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), kPi * 21.0, 1.0e-3);

    // A corner in the section gets the bend radius.
    const auto rim =
        SheetMetalEngine::MakeContourRoll({Line({20.0, 0.0}, {20.0, 40.0}), Line({20.0, 40.0}, {40.0, 40.0})}, plane, spec);
    ASSERT_TRUE(rim.ok) << rim.error;
    ExpectOneSolid(rim.value);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(rim.value).value.max.x, 40.0, 0.01);

    EXPECT_NE(SheetMetalEngine::MakeContourRoll({Line({-5.0, 0.0}, {20.0, 0.0})}, plane, spec).error.find("one side"),
              std::string::npos);
    spec.angleDeg = 360.0;
    EXPECT_NE(SheetMetalEngine::MakeContourRoll({Line({20.0, 0.0}, {20.0, 40.0})}, plane, spec).error.find("359"),
              std::string::npos);
}

TEST(SheetMetalShapeTest, LoftedFlangeLeadsFromARectangleToACircle) {
    const Plane3 low{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    const Plane3 high{{0.0, 0.0, 60.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    LoftFlangeSpec spec;
    spec.thicknessMm = 1.0;
    spec.radiusMm = 1.0;
    spec.facets = 4;
    const auto duct = SheetMetalEngine::MakeLoftedFlange(Rectangle(100.0, 80.0), low, {Circle({0.0, 0.0}, 30.0)}, high, spec);
    ASSERT_TRUE(duct.ok) << duct.error;
    ExpectOneSolid(duct.value);
    const auto box = KernelAdapter::ComputeBoundingBox(duct.value).value;
    EXPECT_NEAR(box.SizeZ(), 60.0, 1.0e-3) << "the ends lie in the sketches";
    EXPECT_NEAR(box.SizeX(), 100.0, 0.1);
    EXPECT_NEAR(box.SizeY(), 80.0, 0.1);

    const auto flat = Pattern(duct.value);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 16U);
    EXPECT_NEAR(FlatArea(flat.value) * spec.thicknessMm, Volume(duct.value), 0.02 * Volume(duct.value));
}

TEST(SheetMetalShapeTest, LoftedFlangeTakesSteepWalls) {
    const Plane3 low{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    const Plane3 high{{0.0, 0.0, 50.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    LoftFlangeSpec spec;
    spec.thicknessMm = 1.0;
    spec.radiusMm = 3.0;
    for (const int facets : {1, 4}) {
        spec.facets = facets;
        const auto hood = SheetMetalEngine::MakeLoftedFlange(Rectangle(80.0, 64.0), low, {Circle({0.0, 0.0}, 20.0)}, high, spec);
        ASSERT_TRUE(hood.ok) << facets << ": " << hood.error;
        ExpectOneSolid(hood.value);
        const auto flat = Pattern(hood.value);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_EQ(flat.value.bends.size(), 4U * static_cast<unsigned>(facets));
    }
}

TEST(SheetMetalShapeTest, LoftedFlangeMakesAConeOnEitherSide) {
    const Plane3 low{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    const Plane3 high{{0.0, 0.0, 50.0}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}}; // Seen from the other side
    LoftFlangeSpec spec;
    spec.thicknessMm = 1.0;
    spec.radiusMm = 1.0;
    const double side = std::hypot(50.0, 20.0);
    for (const bool outwards : {false, true}) {
        spec.outwards = outwards;
        const auto cone = SheetMetalEngine::MakeLoftedFlange({Circle({0.0, 0.0}, 50.0)}, low, {Circle({0.0, 0.0}, 30.0)}, high, spec);
        ASSERT_TRUE(cone.ok) << cone.error;
        ExpectOneSolid(cone.value);
        const double middle = 40.0 + (outwards ? 0.5 : -0.5);
        EXPECT_NEAR(Volume(cone.value), 2.0 * kPi * middle * side, 0.02 * 2.0 * kPi * middle * side);
        const auto flat = Pattern(cone.value);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_EQ(flat.value.bends.size(), 24U);
    }
}

TEST(SheetMetalShapeTest, LoftedFlangeTakesOpenSketches) {
    const Plane3 low{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    const Plane3 high{{0.0, 0.0, 60.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    LoftFlangeSpec spec;
    spec.thicknessMm = 1.0;
    spec.radiusMm = 1.0;
    spec.facets = 3;
    const auto channel = [](double half, double depth) {
        return std::vector<ProfileCurve>{Line({-half, depth}, {-half, 0.0}), Line({-half, 0.0}, {half, 0.0}), Line({half, 0.0}, {half, depth})};
    };
    ProfileCurve arc;
    arc.kind = SketchCurveKind::Arc;
    arc.points = {{0.0, 25.0}, {-25.0, 25.0}, {25.0, 25.0}};
    const auto check = [&](const std::vector<ProfileCurve>& first, const std::vector<ProfileCurve>& second, std::size_t bends) {
        for (const bool outwards : {false, true}) {
            spec.outwards = outwards;
            const auto sheet = SheetMetalEngine::MakeLoftedFlange(first, low, second, high, spec);
            ASSERT_TRUE(sheet.ok) << bends << (outwards ? " outside: " : " inside: ") << sheet.error;
            ExpectOneSolid(sheet.value);
            EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(sheet.value).value.SizeZ(), 60.0, 1.0e-3);
            const auto flat = Pattern(sheet.value);
            ASSERT_TRUE(flat.ok) << bends << (outwards ? " outside: " : " inside: ") << flat.error;
            EXPECT_EQ(flat.value.bends.size(), bends);
            EXPECT_NEAR(FlatArea(flat.value) * spec.thicknessMm, Volume(sheet.value), 0.02 * Volume(sheet.value));
        }
    };
    check(channel(40.0, 30.0), channel(25.0, 20.0), 2U);
    check(channel(40.0, 40.0), {arc}, 6U);
    check({arc}, channel(40.0, 40.0), 6U);
    // An L, drawn the other way around in the second sketch
    check({Line({0.0, 0.0}, {50.0, 0.0}), Line({50.0, 0.0}, {50.0, 40.0})}, {Line({40.0, 30.0}, {40.0, 5.0}), Line({40.0, 5.0}, {0.0, 5.0})}, 1U);

    const auto error = [&](const std::vector<ProfileCurve>& first, const std::vector<ProfileCurve>& second) {
        return SheetMetalEngine::MakeLoftedFlange(first, low, second, high, spec).error;
    };
    EXPECT_NE(error(channel(40.0, 30.0), {Line({0.0, 0.0}, {50.0, 0.0}), Line({50.0, 0.0}, {50.0, 40.0})}).find("point the same way"), std::string::npos);
    EXPECT_NE(error({Line({0.0, 0.0}, {50.0, 0.0})}, {Line({0.0, 0.0}, {40.0, 0.0})}).find("needs no bends"), std::string::npos);
    const std::vector<ProfileCurve> step{Line({0.0, 0.0}, {20.0, 0.0}), Line({20.0, 0.0}, {20.0, 20.0}), Line({20.0, 20.0}, {40.0, 20.0})};
    EXPECT_NE(error(step, step).find("one way only"), std::string::npos);
}

TEST(SheetMetalShapeTest, LoftedFlangeExplainsWhatIsWrong) {
    const Plane3 low{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    Plane3 high = low;
    const auto error = [&](const std::vector<ProfileCurve>& first) {
        return SheetMetalEngine::MakeLoftedFlange(first, low, {Circle({0.0, 0.0}, 30.0)}, high, {}).error;
    };
    EXPECT_NE(error(Rectangle(80.0, 80.0)).find("parallel planes"), std::string::npos);
    high.origin.z = 50.0;
    EXPECT_NE(error({Line({0.0, 0.0}, {50.0, 0.0}), Line({50.0, 0.0}, {50.0, 50.0})}).find("Close it"), std::string::npos);
    EXPECT_NE(error({Line({0.0, 0.0}, {60.0, 0.0}), Line({60.0, 0.0}, {60.0, 60.0}), Line({60.0, 60.0}, {30.0, 20.0}),
                     Line({30.0, 20.0}, {0.0, 60.0}), Line({0.0, 60.0}, {0.0, 0.0})})
                  .find("bulge outwards"),
              std::string::npos);
}
