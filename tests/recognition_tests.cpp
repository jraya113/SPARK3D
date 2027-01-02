#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/recognition/shape_signature.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <BRepBuilderAPI_NurbsConvert.hxx>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::HoleSpec;
using kernel::HoleType;
using kernel::KernelAdapter;
using kernel::Shape;
namespace param = document::param;

namespace {

Shape Box(double x, double y, double z, kernel::Vec3 at = {}) {
    return KernelAdapter::MakeBox(x, y, z, at).value;
}
Shape Cylinder(double radius, double height, kernel::Vec3 at = {}, kernel::Vec3 direction = {0, 0, 1}) {
    return KernelAdapter::MakeCylinder(radius, height, {at, direction}).value;
}
Shape Join(const Shape& a, const Shape& b) {
    return KernelAdapter::Boolean(a, b, BooleanOp::Fuse).value;
}
Shape Minus(const Shape& a, const Shape& b) {
    return KernelAdapter::Boolean(a, b, BooleanOp::Cut).value;
}
Shape Drill(const Shape& body, HoleSpec spec) {
    const auto made = KernelAdapter::MakeHole(body, spec);
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}
HoleSpec Through(double diameter, kernel::Vec3 at, kernel::Vec3 into = {0, 0, -1}) {
    HoleSpec spec;
    spec.axis = {at, into};
    spec.diameter = diameter;
    spec.throughAll = true;
    return spec;
}

/// Edges that run along Z, or all edges in a horizontal plane at `level`.
std::vector<int> UprightEdges(const Shape& body) {
    std::vector<int> out;
    for (const auto& e : KernelAdapter::EnumerateEdges(body)) {
        if (std::abs(e.end.z - e.start.z) > 1.0e-6 && std::hypot(e.end.x - e.start.x, e.end.y - e.start.y) < 1.0e-6) {
            out.push_back(e.index);
        }
    }
    return out;
}
std::vector<int> EdgesAtLevel(const Shape& body, double level) {
    std::vector<int> out;
    for (const auto& e : KernelAdapter::EnumerateEdges(body)) {
        if (std::abs(e.bounds.min.z - level) < 1.0e-5 && std::abs(e.bounds.max.z - level) < 1.0e-5) {
            out.push_back(e.index);
        }
    }
    return out;
}

/// Writes the features one per line, to see in a failed test what was found.
std::string Describe(const recognition::Recognition& found) {
    std::string out;
    for (const auto& f : found.features) {
        out += "  " + f.name + " (" + f.id + ")";
        for (const auto& [name, value] : f.parameters) {
            out += " " + name + "=" + std::to_string(value);
        }
        out += "\n";
    }
    return out;
}

recognition::Recognition Recognize(const Shape& part) {
    const auto found = recognition::RecognizeFeatures(part);
    EXPECT_TRUE(found.ok) << found.error;
    if (!found) {
        return {};
    }
    const auto& c = found.value.comparison;
    EXPECT_TRUE(c.Matches()) << "volume " << c.originalVolume << " -> " << c.rebuiltVolume << ", gap " << c.largestGap
                             << '\n'
                             << Describe(found.value);
    return found.value;
}

const FeatureNode* Find(const recognition::Recognition& found, FeatureType type, int nth = 0) {
    for (const auto& f : found.features) {
        if (f.type == type && nth-- == 0) {
            return &f;
        }
    }
    return nullptr;
}

double Value(const FeatureNode* f, const char* name) {
    return f != nullptr && f->parameters.contains(name) ? f->parameters.at(name) : -1.0;
}

/// A document that holds `part` as if it came from a file.
std::string Import(DocumentSession& session, const Shape& part) {
    FeatureNode f;
    f.type = FeatureType::ImportedBody;
    f.name = "Part";
    f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(part).value);
    const auto added = session.AddFeature(f);
    EXPECT_TRUE(added.ok) << added.error;
    return session.ListFeatures().back().id;
}

double Alike(const Shape& a, const Shape& b) {
    const auto first = recognition::DescribeShape(a);
    const auto second = recognition::DescribeShape(b);
    EXPECT_TRUE(first.ok && second.ok) << first.error << second.error;
    return recognition::Similarity(first.value, second.value);
}

TEST(ShapeSignatureTest, FindsTheSameFormAtAnotherPlaceAndSize) {
    const Shape plate = Drill(Box(80, 50, 10), Through(12, {20, 25, 10}));
    const Shape moved = kernel::PlaceOnFrame(plate, {{40, -7, 3}, {1, 0, 0}, {0, 1, 0}}).value;
    EXPECT_GT(Alike(plate, moved), 0.97);
    const Shape twice = Drill(Box(160, 100, 20), Through(24, {40, 50, 20}));
    EXPECT_GT(Alike(plate, twice), 0.97);
    EXPECT_NEAR(recognition::SizeRatio(recognition::DescribeShape(plate).value, recognition::DescribeShape(twice).value), 2.0, 1e-3);
}

TEST(ShapeSignatureTest, RanksShapesByHowMuchTheyDiffer) {
    const Shape plate = Drill(Box(80, 50, 10), Through(12, {20, 25, 10}));
    const double otherHole = Alike(plate, Drill(Box(80, 50, 10), Through(8, {60, 25, 10})));
    const double thicker = Alike(plate, Box(80, 50, 20));
    const double shaft = Alike(plate, Cylinder(8, 120));
    EXPECT_GT(otherHole, 0.85);
    EXPECT_LT(otherHole, 0.999);
    EXPECT_GT(otherHole, thicker + 0.05);
    EXPECT_GT(thicker, shaft + 0.1);
    EXPECT_LT(shaft, 0.4);
}

TEST(ShapeSignatureTest, KeepsAsText) {
    const auto made = recognition::DescribeShape(Join(Box(20, 20, 5), Cylinder(4, 30, {10, 10, 0})));
    ASSERT_TRUE(made) << made.error;
    const auto read = recognition::SignatureFrom(recognition::ToText(made.value));
    ASSERT_TRUE(read);
    EXPECT_NEAR(recognition::Similarity(made.value, *read), 1.0, 1e-6);
    EXPECT_NEAR(read->volume, made.value.volume, made.value.volume * 1e-5);
    EXPECT_FALSE(recognition::SignatureFrom(""));
    EXPECT_FALSE(recognition::SignatureFrom("shape0 1 2 3"));
    EXPECT_FALSE(recognition::SignatureFrom("shape1 1 2 nan"));
    EXPECT_FALSE(recognition::SignatureFrom(recognition::ToText(made.value).substr(0, 80)));
    EXPECT_FALSE(recognition::DescribeShape({}));
}

} // namespace

TEST(Recognition, BlockIsOneExtrusionWithDimensions) {
    const auto found = Recognize(Box(40, 30, 12, {5, 6, 7}));
    EXPECT_TRUE(found.complete);
    ASSERT_EQ(found.features.size(), 2u);
    EXPECT_EQ(found.counts.extrusions, 1);
    const auto& sketch = *found.features.front().sketch;
    const sketch::SketchEditor editor(sketch);
    EXPECT_EQ(editor.Status().dof, 0);
    EXPECT_EQ(editor.Status().status, sketch::SolveStatus::Okay);
}

TEST(Recognition, PlateWithHolesFilletsAndChamfers) {
    Shape plate = Box(100, 60, 10);
    plate = KernelAdapter::FilletEdges(plate, UprightEdges(plate), 8.0).value;
    for (const double x : {12.0, 88.0}) {
        for (const double y : {12.0, 48.0}) {
            plate = Drill(plate, Through(6.0, {x, y, 10}));
        }
    }
    HoleSpec bore;
    bore.type = HoleType::Counterbore;
    bore.axis = {{50, 30, 10}, {0, 0, -1}};
    bore.diameter = 9.0;
    bore.cboreDiameter = 16.0;
    bore.cboreDepth = 4.0;
    bore.throughAll = true;
    plate = Drill(plate, bore);
    std::vector<int> top;
    for (const auto& e : KernelAdapter::EnumerateEdges(plate)) {
        if (std::abs(e.bounds.min.z - 10) < 1.0e-5 && !e.closed) {
            top.push_back(e.index);
        }
    }
    plate = KernelAdapter::ChamferEdges(plate, top, 1.0).value;

    const auto found = Recognize(plate);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 1);
    EXPECT_EQ(found.counts.pockets, 0);
    EXPECT_EQ(found.counts.holes, 2); // The counterbore, and one of the four in the corners
    EXPECT_EQ(found.counts.patterns, 1);
    EXPECT_EQ(found.counts.fillets, 1);
    EXPECT_EQ(found.counts.chamfers, 1);
    EXPECT_NEAR(Value(Find(found, FeatureType::Fillet), param::kRadius), 8.0, 1.0e-9);
    EXPECT_NEAR(Value(Find(found, FeatureType::Chamfer), param::kDistance), 1.0, 1.0e-9);
    int counterbores = 0;
    for (const auto& f : found.features) {
        counterbores += f.type == FeatureType::Hole && f.parameters.at(param::kKind) == 1.0;
    }
    EXPECT_EQ(counterbores, 1);
}

TEST(Recognition, EveryKindOfHole) {
    Shape block = Box(120, 40, 30);
    HoleSpec drilled;
    drilled.axis = {{15, 20, 30}, {0, 0, -1}};
    drilled.diameter = 8.0;
    drilled.depth = 18.0;
    drilled.pointAngleDeg = 118.0;
    block = Drill(block, drilled);
    HoleSpec sunk = Through(6.0, {40, 20, 30});
    sunk.type = HoleType::Countersink;
    sunk.csinkDiameter = 12.0;
    sunk.csinkAngleDeg = 90.0;
    block = Drill(block, sunk);
    HoleSpec flat;
    flat.axis = {{65, 20, 30}, {0, 0, -1}};
    flat.diameter = 10.0;
    flat.depth = 12.0;
    block = Drill(block, flat);
    block = Drill(block, Through(7.0, {90, 40, 15}, {0, -1, 0}));
    // Recessed from both sides.
    HoleSpec both = Through(5.0, {108, 20, 30});
    both.type = HoleType::Counterbore;
    both.cboreDiameter = 10.0;
    both.cboreDepth = 5.0;
    block = Drill(block, both);
    HoleSpec below;
    below.axis = {{108, 20, 0}, {0, 0, 1}};
    below.diameter = 8.0;
    below.depth = 6.0;
    block = Drill(block, below);

    const auto found = Recognize(block);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 1);
    EXPECT_EQ(found.counts.holes, 6);
    bool drill = false;
    for (const auto& f : found.features) {
        drill = drill || (f.type == FeatureType::Hole && std::abs(Value(&f, param::kPointAngleDeg) - 118.0) < 1.0e-6 &&
                          std::abs(Value(&f, param::kDepth) - 18.0) < 1.0e-6);
    }
    EXPECT_TRUE(drill);
}

TEST(Recognition, PocketWithIslandAndRoundCorners) {
    Shape block = Box(80, 60, 20);
    Shape pocket = Box(60, 40, 8, {10, 10, 12});
    pocket = KernelAdapter::FilletEdges(pocket, UprightEdges(pocket), 5.0).value;
    block = Minus(block, pocket);
    block = Join(block, Cylinder(6, 8, {40, 30, 12}));
    const auto found = Recognize(block);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 2);
    EXPECT_EQ(found.counts.pockets, 1);
    EXPECT_EQ(found.counts.fillets, 1);
}

TEST(Recognition, BracketWithRibbedShape) {
    // A base plate with an upright wall that is narrower than the plate, and holes in both.
    Shape bracket = Join(Box(80, 50, 8), Box(8, 30, 40, {0, 10, 8}));
    bracket = Drill(bracket, Through(6.0, {50, 25, 8}));
    bracket = Drill(bracket, Through(10.0, {8, 25, 32}, {-1, 0, 0}));
    const auto found = Recognize(bracket);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 2);
    EXPECT_EQ(found.counts.pockets, 0);
    EXPECT_EQ(found.counts.holes, 2);
}

TEST(Recognition, SlotsAndSteps) {
    Shape block = Box(100, 60, 30);
    block = Minus(block, Box(100, 10, 12, {0, 10, 18}));
    block = Minus(block, Box(100, 10, 12, {0, 40, 18}));
    block = Minus(block, Box(20, 60, 10, {80, 0, 20}));
    const auto found = Recognize(block);
    EXPECT_TRUE(found.complete);
    // The slots run all the way, so they are part of the profile. The step at the end is not.
    EXPECT_EQ(found.counts.extrusions, 1);
    EXPECT_EQ(found.counts.pockets, 1);
}

TEST(Recognition, TurnedShaft) {
    Shape shaft = Join(Cylinder(20, 30), Cylinder(12, 40, {0, 0, 30}));
    shaft = Join(shaft, KernelAdapter::MakeCone(12, 6, 15, {{0, 0, 70}, {0, 0, 1}}).value);
    shaft = Drill(shaft, Through(6.0, {0, 0, 85}));
    std::vector<int> bottom;
    for (const int e : EdgesAtLevel(shaft, 0.0)) {
        if (KernelAdapter::EnumerateEdges(shaft)[static_cast<std::size_t>(e)].radius > 10) {
            bottom.push_back(e);
        }
    }
    shaft = KernelAdapter::ChamferEdges(shaft, bottom, 2.0).value;
    const auto found = Recognize(shaft);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.revolutions, 1);
    EXPECT_EQ(found.counts.holes, 1);
    EXPECT_EQ(found.counts.chamfers, 1);
}

TEST(Recognition, ShaftWithKeywayFlatAndPin) {
    // The keyway, the flat and the pin all meet the round surface of the shaft.
    Shape shaft = Join(Cylinder(20, 60), Cylinder(12, 40, {0, 0, 60}));
    shaft = Minus(shaft, Box(10, 8, 30, {15, -4, 10}));
    shaft = Minus(shaft, Box(10, 40, 20, {9, -20, 80}));
    shaft = Join(shaft, Cylinder(4, 30, {0, 0, 30}, {-1, 0, 0}));
    const auto found = Recognize(shaft);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.revolutions, 1);
    EXPECT_EQ(found.counts.pockets, 2);
    EXPECT_EQ(found.counts.extrusions, 1);
}

/// A flange whose sizes are a little off, as if it had been measured.
Shape MeasuredFlange() {
    Shape flange = Join(Cylinder(40.008, 9.995), Cylinder(19.993, 30.007));
    flange = Drill(flange, Through(20.011, {0.004, -0.003, 40}));
    for (int i = 0; i < 6; ++i) {
        const double turn = i * std::numbers::pi / 3.0, off = 0.004 * (i % 3 - 1);
        flange = Drill(flange, Through(8.0 + off, {31.0 * std::cos(turn) + off, 31.0 * std::sin(turn) - off, 9.995}));
    }
    return flange;
}

TEST(Recognition, MeasuredSizesBecomeRoundAndEqualHolesAPattern) {
    recognition::RecognitionOptions options;
    options.slack = 0.03;
    const auto found = recognition::RecognizeFeatures(MeasuredFlange(), options);
    ASSERT_TRUE(found.ok) << found.error;
    const auto text = Describe(found.value);
    EXPECT_TRUE(found.value.complete) << text;
    EXPECT_EQ(found.value.counts.holes, 2) << text; // The one in the middle, and one of the six
    EXPECT_EQ(found.value.counts.patterns, 1) << text;
    const auto* pattern = Find(found.value, FeatureType::PatternCircular);
    ASSERT_NE(pattern, nullptr) << text;
    EXPECT_NEAR(Value(pattern, param::kCount), 6.0, 1.0e-9);

    // Exactly the part that was meant
    DocumentSession session;
    ASSERT_TRUE(session.AddFeatures(found.value.features).ok);
    const double meant = std::numbers::pi * (40 * 40 * 10 + 20 * 20 * 20 - 10 * 10 * 30 - 6 * 4 * 4 * 10);
    EXPECT_NEAR(session.GetBodyVolume(session.ListBodies().front().id).value, meant, 1.0e-3) << text;
}

TEST(Recognition, WithoutSlackEverySizeAndHoleStaysAsItIs) {
    const auto found = Recognize(MeasuredFlange());
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.holes, 7);
    EXPECT_EQ(found.counts.patterns, 0);
}

TEST(Recognition, HolesInRowsAndPairsOfPocketsRepeat) {
    Shape plate = Box(100, 60, 8, {-50, -30, 0});
    for (const double x : {-20.0, 0.0, 20.0}) {
        for (const double y : {-15.0, 15.0}) {
            plate = Drill(plate, Through(6, {x, y, 8}));
        }
    }
    for (const double x : {-45.0, 35.0}) {
        plate = Minus(plate, Box(10, 40, 5, {x, -20, 5}));
    }
    recognition::RecognitionOptions options;
    options.slack = 0.02;
    const auto found = recognition::RecognizeFeatures(plate, options);
    ASSERT_TRUE(found.ok) << found.error;
    const auto text = Describe(found.value);
    EXPECT_TRUE(found.value.complete) << text;
    EXPECT_EQ(found.value.counts.holes, 1) << text;
    EXPECT_NE(Find(found.value, FeatureType::PatternRectangular), nullptr) << text;
    EXPECT_NE(Find(found.value, FeatureType::Mirror), nullptr) << text;
    EXPECT_LT(found.value.comparison.largestGap, 1.0e-4) << text;
}

TEST(Recognition, APinWithConesAndAFlatSide) {
    // The flat side cuts both cones, where its border is a curve without a size.
    const auto cone = [](double z, double from, double to) { return KernelAdapter::MakeCone(from, to, 2, {{0, 0, z}, {0, 0, 1}}).value; };
    Shape pin = Join(Join(Cylinder(5, 12), cone(12, 5, 3)), cone(-2, 3, 5));
    pin = Minus(pin, Box(4, 20, 40, {4, -10, -10}));
    const auto found = Recognize(pin);
    EXPECT_TRUE(found.complete) << Describe(found);
    EXPECT_EQ(found.counts.revolutions, 1);
    EXPECT_EQ(found.counts.pockets, 1);
}

TEST(Recognition, SplinesThatAreReallyPlanesAndCylinders) {
    // Several programs write all faces of a part as splines.
    Shape plate = Drill(Box(60, 40, 10), Through(8.0, {20, 20, 10}));
    plate = Join(plate, Cylinder(7, 12, {45, 20, 10}));
    const auto splines =
        kernel::FromOcctShape(BRepBuilderAPI_NurbsConvert(kernel::OcctShape(plate), true).Shape());
    const auto found = Recognize(splines);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 2);
    EXPECT_EQ(found.counts.holes, 1);
}

TEST(Recognition, RoundsWhatAFileLeftInexact) {
    const auto found = Recognize(Box(60.00002, 39.99998, 10.00001));
    ASSERT_EQ(found.features.size(), 2U);
    EXPECT_DOUBLE_EQ(found.features[1].parameters.at(param::kDistance), 10.0);
}

TEST(Recognition, PartInAnyDirection) {
    Shape plate = Minus(Box(60, 40, 10), Box(30, 20, 4, {15, 10, 6}));
    plate = Drill(plate, Through(5.0, {7, 7, 10}));
    plate = kernel::RotateShape(plate, {{3, 4, 5}, {1, 2, 3}}, 37.0).value;
    const auto found = Recognize(plate);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.extrusions, 1);
    EXPECT_EQ(found.counts.pockets, 1);
    EXPECT_EQ(found.counts.holes, 1);
}

TEST(Recognition, FilletsOfDifferentSizesThatMeet) {
    Shape block = Box(50, 40, 20);
    block = KernelAdapter::FilletEdges(block, UprightEdges(block), 8.0).value;
    std::vector<int> top = EdgesAtLevel(block, 20.0);
    block = KernelAdapter::FilletEdges(block, top, 2.0).value;
    const auto found = Recognize(block);
    EXPECT_TRUE(found.complete);
    EXPECT_EQ(found.counts.fillets, 2);
    EXPECT_EQ(found.counts.extrusions, 1);
}

/// A body with a waist. No flat face shows the outline there.
kernel::Result<Shape> Waisted() {
    const auto lower = KernelAdapter::MakeRectangleFace(60, 40, {{-30, -20, 0}, {0, 0, 1}, {1, 0, 0}});
    const auto waist = KernelAdapter::MakeCircleFace(12, {{3, 0, 14}, {0, 0, 1}, {1, 0, 0}});
    const auto upper = KernelAdapter::MakeRectangleFace(50, 40, {{-25, -20, 30}, {0, 0, 1}, {1, 0, 0}});
    return KernelAdapter::Loft({lower.value, waist.value, upper.value});
}

TEST(Recognition, KeepsWhatItCannotExplain) {
    // A free form body with a drilled hole: the hole becomes a feature, the rest stays.
    const auto body = Waisted();
    ASSERT_TRUE(body.ok) << body.error;
    const Shape part = Drill(body.value, Through(8.0, {0, 0, 30}));
    const auto found = Recognize(part);
    EXPECT_FALSE(found.complete);
    ASSERT_FALSE(found.features.empty());
    EXPECT_EQ(found.features.front().type, FeatureType::ImportedBody);
    EXPECT_EQ(found.counts.holes, 1);
}

TEST(Recognition, SaysWhenThereIsNothingToFind) {
    const auto found = recognition::RecognizeFeatures(Waisted().value);
    EXPECT_FALSE(found.ok);
    EXPECT_FALSE(found.error.empty());
    EXPECT_FALSE(recognition::RecognizeFeatures({}).ok);
    EXPECT_FALSE(recognition::RecognizeFeatures(KernelAdapter::MakeRectangleFace(6, 4).value).ok);
}

TEST(Recognition, ComparisonShowsADifference) {
    const auto same = recognition::CompareSolids(Box(10, 10, 10), Box(10, 10, 10));
    ASSERT_TRUE(same.ok);
    EXPECT_TRUE(same.value.Matches());
    const auto other = recognition::CompareSolids(Box(10, 10, 10), Box(10, 10, 10.5));
    ASSERT_TRUE(other.ok);
    EXPECT_FALSE(other.value.Matches());
    EXPECT_NEAR(other.value.largestGap, 0.5, 1.0e-6);
}

TEST(Recognition, ReplacesAnImportAndKeepsLaterFeatures) {
    DocumentSession session;
    session.SetSketchSolver(sketch::SolveConstraints);
    Shape part = Drill(Box(60, 40, 10), Through(6.0, {20, 20, 10}));
    const std::string import = Import(session, part);
    // A feature that was added by hand on top of the import.
    std::string top;
    for (const auto& f : session.ListFaces("body_1")) {
        if (f.info.normal.z > 0.9) {
            top = f.id;
        }
    }
    ASSERT_TRUE(session.PushPullFace("body_1", top, 5.0).ok);
    ASSERT_TRUE(session.AssignBoundaryGroup("load", "body_1", {top}));
    const double volume = session.GetBodyVolume("body_1").value;

    EXPECT_EQ(recognition::ImportOf(session, "body_1"), import);
    const auto found = recognition::RecognizeImport(session, import);
    ASSERT_TRUE(found.ok) << found.error;
    const auto replaced = recognition::UseFeatures(session, import, found.value);
    ASSERT_TRUE(replaced.ok) << replaced.error;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, volume, 1.0e-3);
    EXPECT_TRUE(replaced.lostReferences.empty());
    EXPECT_EQ(session.ResolveBoundaryFaceIndices("load").size(), 1u);
    EXPECT_TRUE(recognition::ImportOf(session, "body_1").empty());

    // The hole is a feature now, so its size can be changed.
    std::string hole;
    std::string sketch;
    for (const auto& f : session.ListFeatures()) {
        hole = f.type == FeatureType::Hole ? f.id : hole;
        sketch = f.type == FeatureType::Sketch && sketch.empty() ? f.id : sketch;
    }
    const auto wider = session.SetParameter(hole, param::kDiameter, 10.0);
    ASSERT_TRUE(wider.ok) << wider.error;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (60 * 40 - 25 * 3.14159265358979) * 15, 1.0e-2);

    // So is the outline.
    sketch::SketchEditor editor(*session.GetFeature(sketch)->sketch);
    int length = 0;
    for (const auto& c : editor.Data().constraints) {
        if (std::abs(c.value - 60.0) < 1.0e-9) {
            length = c.id;
        }
    }
    ASSERT_NE(length, 0);
    EXPECT_EQ(editor.SetDimension(length, 80.0), "");
    const auto longer = session.SetSketch(sketch, editor.Data());
    ASSERT_TRUE(longer.ok) << longer.error;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, (80 * 40 - 25 * 3.14159265358979) * 15, 1.0e-2);

    const auto features = session.ListFeatures().size();
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(session.Undo().ok);
    }
    EXPECT_LT(session.ListFeatures().size(), features);
    EXPECT_EQ(recognition::ImportOf(session, "body_1"), import);
}

TEST(Recognition, SavedDocumentKeepsSketchesOnFreePlanes) {
    DocumentSession session;
    const Shape part = kernel::RotateShape(Box(30, 20, 10), {{1, 2, 3}, {1, 2, 3}}, 25.0).value;
    const std::string import = Import(session, part);
    const auto found = recognition::RecognizeImport(session, import);
    ASSERT_TRUE(found.ok) << found.error;
    ASSERT_TRUE(recognition::UseFeatures(session, import, found.value).ok);
    DocumentSession other;
    const auto loaded = other.LoadState(session.ExportState());
    ASSERT_TRUE(loaded.ok) << loaded.error;
    EXPECT_NEAR(other.GetBodyVolume("body_1").value, 6000.0, 1.0e-3);
}
