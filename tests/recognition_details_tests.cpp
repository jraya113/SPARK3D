// Find Features on hollow housings, threads and wheels with arms.
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
namespace param = document::param;

namespace {

Shape Got(const kernel::Result<Shape>& made) {
    EXPECT_TRUE(made.ok) << made.error;
    return made.value;
}
Shape Box(double x, double y, double z, kernel::Vec3 at = {}) {
    return Got(KernelAdapter::MakeBox(x, y, z, at));
}
Shape Cylinder(double radius, double height, kernel::Vec3 at) {
    return Got(KernelAdapter::MakeCylinder(radius, height, {at, {0, 0, 1}}));
}
Shape Join(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Fuse));
}
Shape Minus(const Shape& a, const Shape& b) {
    return Got(KernelAdapter::Boolean(a, b, BooleanOp::Cut));
}

const FeatureNode* First(const std::vector<FeatureNode>& features, FeatureType type) {
    const auto found = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.type == type; });
    return found == features.end() ? nullptr : &*found;
}

/// A turned body with a domed top and round grips in its side. Where the rounding along them meets the dome, it is
/// freely formed.
Shape Knob(double radius, int grips) {
    constexpr double kGrip = 6.0;
    const Shape dome = Got(KernelAdapter::MakeSphere(3.0 * radius, {0, 0, 14.0 - 3.0 * radius}));
    Shape knob = Got(KernelAdapter::Boolean(Cylinder(radius, 20, {}), dome, BooleanOp::Common));
    std::vector<gp_Ax1> axes;
    for (int i = 0; i < grips; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / grips;
        const kernel::Vec3 at{(radius + 4.0) * std::cos(angle), (radius + 4.0) * std::sin(angle), -1.0};
        knob = Minus(knob, Cylinder(kGrip, 30, at));
        axes.emplace_back(gp_Pnt(at.x, at.y, at.z), gp_Dir(0, 0, 1));
    }
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(kernel::OcctShape(knob), TopAbs_EDGE, edges);
    std::vector<int> along;
    for (int i = 1; i <= edges.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.FindKey(i)));
        const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
        if (std::any_of(axes.begin(), axes.end(), [&](const auto& axis) { return std::abs(gp_Lin(axis).Distance(middle) - kGrip) < 1.0e-4; })) {
            along.push_back(i - 1);
        }
    }
    return Got(KernelAdapter::FilletEdges(knob, kernel::FilletSpec{along, 1.5, 0.0, false}));
}

/// A document with the features of an imported part instead of the import.
struct Found {
    DocumentSession session;
    recognition::Recognition recognition;
    std::string import;

    explicit Found(const Shape& part, const std::vector<document::ParameterInput>& parameters = {}) {
        session.SetSketchSolver(sketch::SolveConstraints);
        EXPECT_TRUE(session.SetGlobalParameters(parameters).ok);
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(part).value);
        EXPECT_TRUE(session.AddFeature(f).ok);
        import = session.ListFeatures().back().id;
        const auto found = recognition::RecognizeImport(session, import);
        EXPECT_TRUE(found.ok) << found.error;
        recognition = found.value;
        EXPECT_TRUE(recognition.complete);
        EXPECT_TRUE(recognition.comparison.Matches());
        const auto used = recognition::UseFeatures(session, import, recognition);
        EXPECT_TRUE(used.ok) << used.error;
    }

    [[nodiscard]] double Volume() const { return session.GetBodyVolume("body_1").value; }
};

/// The space that a thread with slanted sides takes up around the z axis, or the ridge of one. `root` and `crest` are the
/// radii where the profile is wide and where it is narrow.
Shape Thread(double root, double crest, double from, double pitch, double turns) {
    const std::vector<kernel::Vec2> corners{{root, from}, {crest, from + 0.35 * pitch}, {crest, from + 0.45 * pitch}, {root, from + 0.8 * pitch}};
    std::vector<kernel::ProfileCurve> lines;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        lines.push_back({kernel::SketchCurveKind::Line, {corners[i], corners[(i + 1) % corners.size()]}});
    }
    const auto profile = Got(kernel::MakeProfileFaces(lines, {{}, {0, -1, 0}, {1, 0, 0}}));
    kernel::HelixSpec helix;
    helix.axis = {{}, {0, 0, 1}};
    helix.pitch = pitch;
    helix.turns = turns;
    helix.divided = true;
    return Got(kernel::SweepHelix(profile, helix));
}

/// A lid with a thread inside that runs out through its rim.
Shape Lid(double outer, double height) {
    const Shape cup = Minus(Cylinder(outer, height, {}), Cylinder(outer - 4, height, {0, 0, 2.5}));
    return Minus(cup, Thread(outer - 4.35, outer - 2.6, 4.0, 3.0, height / 3.0));
}

/// A block of 60 x 60 mm with M12 x 1.75 holes that the Hole command made, each so far from its middle.
Shape Tapped(double height, const std::vector<double>& places, const std::map<std::string, double>& more) {
    DocumentSession session;
    FeatureNode block;
    block.type = FeatureType::ImportedBody;
    block.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(Box(60, 60, height)).value);
    EXPECT_TRUE(session.AddFeature(block).ok);
    for (const double place : places) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = "body_1";
        for (const auto& face : session.ListFaces("body_1")) {
            if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && face.info.normal.z > 0.9 && face.info.area > 1000.0) {
                hole.targetFaceId = face.id;
            }
        }
        hole.parameters = {{param::kDiameter, 12}, {param::kPitch, 1.75}, {param::kTapped, 1}, {param::kModeled, 1}, {param::kOffsetU, place}, {param::kOffsetV, 0}};
        for (const auto& [name, value] : more) {
            hole.parameters[name] = value;
        }
        const auto added = session.AddFeature(hole);
        EXPECT_TRUE(added.ok) << added.error;
    }
    return session.GetBodyShape("body_1").value;
}

/// A disc with a hub and arms that bend.
Shape Wheel(int arms, double height) {
    Shape part = Join(Cylinder(35, 3, {}), Cylinder(10, 3 + height, {}));
    const Shape ring = Minus(Cylinder(30, height, {22, 0, 3}), Cylinder(27, height, {22, 0, 3}));
    const Shape arm = Got(KernelAdapter::Boolean(ring, Box(40, 40, height, {-7, 0, 3}), BooleanOp::Common));
    const Shape within = Got(KernelAdapter::Boolean(arm, Cylinder(32, height, {0, 0, 3}), BooleanOp::Common));
    for (int i = 0; i < arms; ++i) {
        part = Join(part, Got(kernel::RotateShape(within, {{}, {0, 0, 1}}, 360.0 * i / arms)));
    }
    return part;
}

} // namespace

TEST(RecognizedDetails, AHollowHousingKeepsItsWall) {
    // Walls of 2 mm, with a lip on the rim and a rib inside
    Shape part = Minus(Box(80, 50, 30), Box(76, 46, 30, {2, 2, 2}));
    part = Join(part, Minus(Box(78, 48, 2, {1, 1, 30}), Box(76, 46, 2, {2, 2, 30})));
    part = Join(part, Box(2, 46, 10, {39, 2, 2}));
    Found found(part);
    const auto* shell = First(found.recognition.features, FeatureType::Shell);
    ASSERT_NE(shell, nullptr);
    EXPECT_NEAR(std::abs(shell->parameters.at(param::kThickness)), 2.0, 1.0e-6);
}

TEST(RecognizedDetails, AThreadInsideComesBackAsACoil) {
    const Found lid(Lid(30, 16));
    EXPECT_EQ(lid.recognition.counts.coils, 1);
    const auto* coil = First(lid.recognition.features, FeatureType::Coil);
    ASSERT_NE(coil, nullptr);
    EXPECT_NEAR(coil->parameters.at(param::kPitch), 3.0, 1.0e-4);
    EXPECT_EQ(coil->booleanOp, BooleanOp::Cut);
}

TEST(RecognizedDetails, AThreadOnAShaftComesBackAsACoil) {
    const Found bolt(Minus(Cylinder(10, 40, {}), Thread(10.5, 8.5, 20.0, 2.5, 9.0)));
    EXPECT_EQ(bolt.recognition.counts.coils, 1);
}

TEST(RecognizedDetails, AThreadThroughAHoleComesBackAsAThread) {
    const Found part(Tapped(15, {0}, {{param::kThroughAll, 1}}));
    const auto* thread = First(part.recognition.features, FeatureType::Thread);
    ASSERT_NE(thread, nullptr);
    EXPECT_NEAR(thread->parameters.at(param::kPitch), 1.75, 1.0e-4);
    EXPECT_EQ(thread->parameters.at(param::kModeled), 1.0);
    EXPECT_NE(First(part.recognition.features, FeatureType::Hole), nullptr);
}

TEST(RecognizedDetails, AThreadInABlindHoleKeepsItsLength) {
    Found part(Tapped(25, {0}, {{param::kDepth, 20}, {param::kThreadDepth, 16}, {param::kPointAngleDeg, 118}}));
    const auto* thread = First(part.recognition.features, FeatureType::Thread);
    ASSERT_NE(thread, nullptr);
    EXPECT_NEAR(thread->parameters.at(param::kLength), 16.0, 1.0e-3);
    const auto changed = part.session.SetParameter(thread->id, param::kLength, 12.0);
    ASSERT_TRUE(changed.ok) << changed.error;
    const Shape wanted = Tapped(25, {0}, {{param::kDepth, 20}, {param::kThreadDepth, 12}, {param::kPointAngleDeg, 118}});
    const auto compared = recognition::CompareSolids(wanted, part.session.GetBodyShape("body_1").value);
    ASSERT_TRUE(compared.ok) << compared.error;
    EXPECT_TRUE(compared.value.Matches());
}

TEST(RecognizedDetails, ThreadsInTwoHolesComeBack) {
    const Found part(Tapped(12, {-15, 15}, {{param::kThroughAll, 1}, {param::kLeftHanded, 1}}));
    EXPECT_EQ(part.recognition.counts.coils, 2);
    const auto* thread = First(part.recognition.features, FeatureType::Thread);
    ASSERT_NE(thread, nullptr);
    EXPECT_EQ(thread->parameters.at(param::kLeftHanded), 1.0);
}

TEST(RecognizedDetails, AThreadBelowACountersinkComesBack) {
    const Found part(Tapped(15, {0}, {{param::kThroughAll, 1}, {param::kKind, static_cast<double>(kernel::HoleType::Countersink)}, {param::kHeadDiameter, 14}}));
    EXPECT_NE(First(part.recognition.features, FeatureType::Thread), nullptr);
}

TEST(RecognizedDetails, AScrewThreadOnAShaftComesBackAsAThread) {
    const Shape shaft = Cylinder(6, 30, {});
    kernel::ThreadCut cut;
    for (int i = 0; i < 3; ++i) {
        cut.faceIndex = kernel::DescribeCylinderFace(shaft, i) ? i : cut.faceIndex;
    }
    cut.pitch = 1.75;
    cut.length = 18;
    cut.fromFarEnd = true;
    const Found bolt(Got(kernel::CutThread(shaft, cut)));
    const auto* thread = First(bolt.recognition.features, FeatureType::Thread);
    ASSERT_NE(thread, nullptr);
    EXPECT_NEAR(thread->parameters.at(param::kLength), 18.0, 1.0e-3);
}

TEST(RecognizedDetails, TheNumberOfArmsCanChange) {
    Found wheel(Wheel(5, 10));
    EXPECT_EQ(wheel.recognition.counts.patterns, 1);
    const auto* pattern = First(wheel.recognition.features, FeatureType::PatternCircular);
    ASSERT_NE(pattern, nullptr);
    EXPECT_EQ(pattern->parameters.at(param::kCount), 5.0);
    const auto changed = wheel.session.SetParameter(pattern->id, param::kCount, 4.0);
    ASSERT_TRUE(changed.ok) << changed.error;
    const auto compared = recognition::CompareSolids(Wheel(4, 10), wheel.session.GetBodyShape("body_1").value);
    ASSERT_TRUE(compared.ok) << compared.error;
    // The pattern may start at another arm, so the wheel can be turned.
    EXPECT_NEAR(compared.value.originalVolume, compared.value.rebuiltVolume, 0.1);
    EXPECT_NEAR(compared.value.originalArea, compared.value.rebuiltArea, 0.1);
}

TEST(RecognizedDetails, TheGripsOfAKnobComeBackWithTheirRounding) {
    Found knob(Knob(20, 5));
    EXPECT_EQ(knob.recognition.counts.fillets, 1);
    const auto* fillet = First(knob.recognition.features, FeatureType::Fillet);
    ASSERT_NE(fillet, nullptr);
    EXPECT_NEAR(fillet->parameters.at(param::kRadius), 1.5, 1.0e-3);
    const auto changed = knob.session.SetParameter(fillet->id, param::kRadius, 1.0);
    EXPECT_TRUE(changed.ok) << changed.error;
}

TEST(RecognizedDetails, AThreadLiesOnItself) {
    const Shape lid = Lid(30, 16);
    const auto same = recognition::CompareSolids(lid, lid);
    ASSERT_TRUE(same.ok) << same.error;
    EXPECT_LT(same.value.largestGap, 1.0e-4);
}

TEST(HelicalCuts, TakeTheirWholeVolumeAway) {
    const Shape cup = Minus(Cylinder(30, 16, {}), Cylinder(26, 16, {0, 0, 2.5}));
    const double before = KernelAdapter::ComputeVolume(cup).value;
    for (const double from : {3.0, 3.7, 4.4}) {
        const Shape groove = Thread(25.65, 27.4, from, 3.0, 3.0);
        const double common = KernelAdapter::ComputeVolume(Got(KernelAdapter::Boolean(cup, groove, BooleanOp::Common))).value;
        const double after = KernelAdapter::ComputeVolume(Minus(cup, groove)).value;
        EXPECT_GT(common, 500.0);
        EXPECT_NEAR(before - after, common, 0.5) << from;
    }
}

TEST(HelicalCuts, AMovedThreadHasItsCenterWhereItShouldBe) {
    const Shape lid = Lid(30, 16);
    const auto here = kernel::VolumeProperties(kernel::OcctShape(lid)).CentreOfMass();
    const auto there = kernel::VolumeProperties(kernel::OcctShape(kernel::TranslateShape(lid, {100, 0, 0}).value)).CentreOfMass();
    EXPECT_NEAR(there.X() - here.X(), 100.0, 1.0e-2);
    EXPECT_NEAR(there.Y(), here.Y(), 1.0e-2);
}

/// Hollow with walls of this thickness, as volume for each mm2 of the faces that have a wall.
double WallOf(const Shape& body, const std::vector<int>& open, double wall) {
    kernel::TopologyHistory history;
    const auto made = KernelAdapter::HollowSolid(body, open, -wall, &history);
    EXPECT_TRUE(made.ok) << made.error;
    if (!made) {
        return 0.0;
    }
    EXPECT_TRUE(KernelAdapter::Validate(made.value).isValid);
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(kernel::OcctShape(body), TopAbs_FACE, faces);
    EXPECT_EQ(history.faces.size(), static_cast<std::size_t>(faces.Extent()));
    double area = 0.0;
    for (int i = 0; i < faces.Extent(); ++i) {
        const bool isOpen = std::find(open.begin(), open.end(), i) != open.end();
        area += isOpen ? 0.0 : kernel::SurfaceProperties(faces(i + 1)).Mass();
        EXPECT_TRUE(isOpen || !history.faces[static_cast<std::size_t>(i)].empty()) << i;
    }
    return KernelAdapter::ComputeVolume(made.value).value / area;
}

int FlatFaceAt(const Shape& body, double z) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(kernel::OcctShape(body), TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto props = kernel::SurfaceProperties(faces(i));
        if (std::abs(props.CentreOfMass().Z() - z) < 1.0e-6) {
            return i - 1;
        }
    }
    return -1;
}

TEST(ThreadedShells, ALidWithAThreadInsideGetsThinWalls) {
    const Shape lid = Lid(30, 12);
    EXPECT_NEAR(WallOf(lid, {}, 0.5), 0.5, 0.05);
    EXPECT_NEAR(WallOf(lid, {FlatFaceAt(lid, 0.0)}, 1.0), 1.0, 0.1);
}

TEST(ThreadedShells, OpeningTheRimLeavesLoosePieces) {
    const Shape lid = Lid(30, 12);
    const auto made = KernelAdapter::HollowSolid(lid, std::vector<int>{FlatFaceAt(lid, 12.0)}, -1.0);
    EXPECT_FALSE(made.ok);
    EXPECT_NE(made.error.find("loose pieces"), std::string::npos) << made.error;
}

TEST(ThreadedShells, AThreadedShaftGetsThinWalls) {
    const Shape shaft = Cylinder(10, 24, {});
    for (const bool leftHanded : {false, true}) {
        kernel::ThreadCut cut;
        cut.faceIndex = FlatFaceAt(shaft, 12.0);
        cut.pitch = 2.0;
        cut.length = 12.0;
        cut.leftHanded = leftHanded;
        const Shape bolt = Got(kernel::CutThread(shaft, cut));
        EXPECT_NEAR(WallOf(bolt, {}, 0.5), 0.5, 0.05) << leftHanded;
    }
}
