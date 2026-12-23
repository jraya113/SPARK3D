#include "spark3d/kernel/bend_part.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt.hxx>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::kernel;
constexpr double kPi = std::numbers::pi;

/// A sheet along x that is 40 wide and 2 thick. It lies on z = 0 and starts at x = -30.
Shape Sheet(double length = 100.0) {
    return KernelAdapter::MakeBox(length, 40.0, 2.0, {-30.0, 0.0, 0.0}).value;
}

/// Bends at the y axis through `point`, towards +z.
BendSpec Across(double radius = 10.0, double angleDegrees = 90.0, Vec3 point = {}) {
    BendSpec spec;
    spec.point = point;
    spec.line = {0.0, 1.0, 0.0};
    spec.up = {0.0, 0.0, 1.0};
    spec.radius = radius;
    spec.angleDegrees = angleDegrees;
    return spec;
}

Shape Drilled(const Shape& body, double x, double y, double radius) {
    const auto drill = KernelAdapter::MakeCylinder(radius, 20.0, {{x, y, -5.0}, {0.0, 0.0, 1.0}});
    return KernelAdapter::Boolean(body, drill.value, BooleanOp::Cut).value;
}

double Volume(const Shape& shape) {
    return KernelAdapter::ComputeVolume(shape).value;
}

int Count(const Shape& shape, FaceSurfaceType type) {
    const auto faces = KernelAdapter::EnumerateFaces(shape);
    return static_cast<int>(std::count_if(faces.begin(), faces.end(), [&](const FaceInfo& f) { return f.surfaceType == type; }));
}

/// The bend of a test, worked out apart from the kernel. Only for bends at a y axis with z up.
struct Rule {
    BendSpec spec;

    [[nodiscard]] double Angle() const { return std::abs(spec.angleDegrees) * kPi / 180.0; }
    [[nodiscard]] double Length() const { return spec.radius * Angle(); }

    [[nodiscard]] Vec3 operator()(const Vec3& p) const {
        const double way = spec.otherSide ? -1.0 : 1.0;      // The bent side is +x or -x
        const double lift = spec.angleDegrees < 0.0 ? -1.0 : 1.0; // The axis lies above or below
        const double start = spec.centered ? -0.5 * Length() : 0.0;
        const double x = way * (p.x - spec.point.x) - start;
        const double reach = spec.radius - lift * (p.z - spec.point.z);
        if (x <= 0.0) {
            return p;
        }
        const double turn = std::min(x, Length()) / spec.radius;
        const double rest = std::max(0.0, x - Length());
        const double across = reach * std::sin(turn) + rest * std::cos(turn);
        const double height = spec.radius - reach * std::cos(turn) + rest * std::sin(turn);
        return {spec.point.x + way * (start + across), p.y, spec.point.z + lift * height};
    }
};

/// How far the bent body lies from where the rule puts points of the faces of the body before.
double Deviation(const Shape& before, const Shape& after, const BendSpec& spec) {
    const Rule rule{spec};
    double worst = 0.0;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(before)) {
        for (const SurfacePlace& place : KernelAdapter::SampleFace(before, face.index, 3)) {
            const Vec3 to = rule(place.at);
            const TopoDS_Shape point = BRepBuilderAPI_MakeVertex(gp_Pnt(to.x, to.y, to.z)).Shape();
            const BRepExtrema_DistShapeShape distance(point, OcctShape(after));
            EXPECT_TRUE(distance.IsDone());
            worst = std::max(worst, distance.Value());
        }
    }
    return worst;
}

/// Bends, and checks that the result is one valid closed solid that follows the rule.
Shape Bent(const Shape& body, const BendSpec& spec, TopologyHistory* history = nullptr) {
    const auto bent = BendSolid(body, spec, history);
    EXPECT_TRUE(bent.ok) << bent.error;
    if (!bent.ok) {
        return {};
    }
    const ValidationReport report = KernelAdapter::Validate(bent.value);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
    const TopoDS_Shape& shape = OcctShape(bent.value);
    EXPECT_TRUE(BRepCheck_Analyzer(shape, true).IsValid());
    for (TopExp_Explorer it(shape, TopAbs_SHELL); it.More(); it.Next()) {
        EXPECT_TRUE(BRep_Tool::IsClosed(it.Current()));
    }
    EXPECT_LT(Deviation(body, bent.value, spec), 1.0e-6);
    return bent.value;
}

/// The volume of a body after the bend, when `flat` of its volume lies in the bent zone and has its
/// middle at this height over the neutral plane, towards the axis.
double BentVolume(const Shape& body, double flat, double middle, double radius) {
    return Volume(body) - flat * middle / radius;
}

TEST(BendPartTest, SheetKeepsTheLengthOfItsNeutralPlane) {
    const Shape sheet = Sheet();
    struct Case {
        double z; // Of the neutral plane
        double angle;
        double radius;
        double x = 0.0; // Of the bend line
    };
    for (const Case& c : {Case{0.0, 90.0, 10.0}, Case{1.0, 90.0, 10.0}, Case{2.0, 90.0, 10.0}, Case{0.0, 180.0, 6.0},
                          Case{2.0, 180.0, 6.0}, Case{1.0, 37.5, 25.0}, Case{0.0, 270.0, 5.0, -28.0}, Case{1.0, -90.0, 10.0},
                          Case{0.0, -120.0, 8.0}, Case{2.0, -45.0, 3.0}}) {
        SCOPED_TRACE("neutral " + std::to_string(c.z) + " angle " + std::to_string(c.angle));
        const BendSpec spec = Across(c.radius, c.angle, {c.x, 0.0, c.z});
        const Shape bent = Bent(sheet, spec);
        ASSERT_FALSE(bent.IsNull());
        // Pappus: the section of 40 by 2 goes along an arc with the radius of its middle.
        const double middle = c.angle > 0.0 ? 1.0 - c.z : c.z - 1.0;
        const double zone = 80.0 * Rule{spec}.Angle() * (c.radius - middle);
        EXPECT_NEAR(Volume(bent), 80.0 * (100.0 - Rule{spec}.Length()) + zone, 1.0e-6);
        EXPECT_NEAR(Volume(bent), BentVolume(sheet, 80.0 * Rule{spec}.Length(), middle, c.radius), 1.0e-6);
        // Two flat faces before, two behind, two round ones, two sides and two ends.
        EXPECT_EQ(KernelAdapter::EnumerateFaces(bent).size(), 10U);
        EXPECT_EQ(Count(bent, FaceSurfaceType::Cylinder), 2);
        EXPECT_EQ(Count(bent, FaceSurfaceType::Plane), 8);
    }
}

TEST(BendPartTest, EndLiesWhereTheArcAndTheRestPutIt) {
    // 30 stay, the arc is 5 pi long, and the rest of 70 - 5 pi stands upright at x = 10 over the bottom.
    const Shape bent = Bent(Sheet(), Across(10.0, 90.0));
    ASSERT_FALSE(bent.IsNull());
    const BoundingBox box = KernelAdapter::ComputeBoundingBox(bent).value;
    EXPECT_NEAR(box.min.x, -30.0, 1.0e-6);
    EXPECT_NEAR(box.max.x, 10.0, 1.0e-6);
    EXPECT_NEAR(box.min.z, 0.0, 1.0e-6);
    EXPECT_NEAR(box.max.z, 10.0 + 70.0 - 5.0 * kPi, 1.0e-6);
    EXPECT_NEAR(box.SizeY(), 40.0, 1.0e-6);

    // Half a turn about the middle of the sheet lays the rest back over the start.
    const Shape folded = Bent(Sheet(), Across(5.0, 180.0, {0.0, 0.0, 1.0}));
    ASSERT_FALSE(folded.IsNull());
    const BoundingBox back = KernelAdapter::ComputeBoundingBox(folded).value;
    EXPECT_NEAR(back.max.x, 6.0, 1.0e-6);
    EXPECT_NEAR(back.max.z, 12.0, 1.0e-6);
    EXPECT_NEAR(back.min.x, -(70.0 - 5.0 * kPi), 1.0e-6);

    // A negative angle goes down.
    const Shape down = Bent(Sheet(), Across(10.0, -90.0, {0.0, 0.0, 2.0}));
    ASSERT_FALSE(down.IsNull());
    const BoundingBox low = KernelAdapter::ComputeBoundingBox(down).value;
    EXPECT_NEAR(low.max.z, 2.0, 1.0e-6);
    EXPECT_NEAR(low.min.z, 2.0 - 10.0 - (70.0 - 5.0 * kPi), 1.0e-6);
    EXPECT_NEAR(low.max.x, 10.0, 1.0e-6);
}

TEST(BendPartTest, OtherSideAndCenteredChooseWhatMoves) {
    BendSpec spec = Across(10.0, 90.0);
    spec.otherSide = true;
    const Shape left = Bent(Sheet(), spec);
    ASSERT_FALSE(left.IsNull());
    BoundingBox box = KernelAdapter::ComputeBoundingBox(left).value;
    EXPECT_NEAR(box.max.x, 70.0, 1.0e-6);
    EXPECT_NEAR(box.min.x, -10.0, 1.0e-6);
    EXPECT_NEAR(box.max.z, 10.0 + 30.0 - 5.0 * kPi, 1.0e-6);
    EXPECT_NEAR(Volume(left), 80.0 * (100.0 - 5.0 * kPi) + 80.0 * 0.5 * kPi * 9.0, 1.0e-6);

    // Half of the arc lies before the line. Its start has not moved.
    spec.otherSide = false;
    spec.centered = true;
    const Shape middle = Bent(Sheet(), spec);
    ASSERT_FALSE(middle.IsNull());
    box = KernelAdapter::ComputeBoundingBox(middle).value;
    EXPECT_NEAR(box.min.x, -30.0, 1.0e-6);
    EXPECT_NEAR(box.max.x, -2.5 * kPi + 10.0, 1.0e-6);
    EXPECT_NEAR(box.max.z, 10.0 + 70.0 - 2.5 * kPi, 1.0e-6);
    EXPECT_NEAR(Volume(middle), Volume(left), 1.0e-6);
}

TEST(BendPartTest, BodyMayEndWithinTheZone) {
    // 10 of the sheet lie behind the line, and the arc would be 15.7 long.
    const Shape bent = Bent(Sheet(40.0), Across(10.0, 90.0));
    ASSERT_FALSE(bent.IsNull());
    EXPECT_NEAR(Volume(bent), BentVolume(Sheet(40.0), 10.0 * 80.0, 1.0, 10.0), 1.0e-6);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(bent).size(), 8U);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(bent).value.max.x, 10.0 * std::sin(1.0), 1.0e-6);

    // And it may start there.
    const Shape whole = Bent(KernelAdapter::MakeBox(10.0, 40.0, 2.0, {2.0, 0.0, 0.0}).value, Across(10.0, 90.0));
    ASSERT_FALSE(whole.IsNull());
    EXPECT_EQ(KernelAdapter::EnumerateFaces(whole).size(), 6U);
}

TEST(BendPartTest, RoundHolesInsideAcrossAndOutsideTheZone) {
    // The zone runs from x = 0 to 5 pi.
    Shape sheet = Sheet();
    sheet = Drilled(sheet, -15.0, 20.0, 4.0); // Before
    sheet = Drilled(sheet, 8.0, 12.0, 3.0);   // Inside
    sheet = Drilled(sheet, 0.0, 30.0, 3.0);   // Half of it
    sheet = Drilled(sheet, 5.0 * kPi + 1.0, 22.0, 2.5); // Across the end
    sheet = Drilled(sheet, 50.0, 20.0, 4.0);  // Behind
    const BendSpec spec = Across(10.0, 90.0);
    TopologyHistory history;
    const Shape bent = Bent(sheet, spec, &history);
    ASSERT_FALSE(bent.IsNull());

    // What lies in the zone gets smaller with its height: it is on the inside of the bend.
    const double r = 2.5;
    const double part = r * r * std::acos(1.0 / r) - std::sqrt(r * r - 1.0); // Of the last hole, before x = 5 pi
    const double area = 5.0 * kPi * 40.0 - kPi * 9.0 - 0.5 * kPi * 9.0 - part;
    EXPECT_NEAR(Volume(bent), BentVolume(sheet, 2.0 * area, 1.0, 10.0), 1.0e-5);

    // The holes outside are still round, the ones across the border are in part.
    EXPECT_GE(Count(bent, FaceSurfaceType::Cylinder), 6);
    const auto before = KernelAdapter::EnumerateFaces(sheet);
    const auto after = KernelAdapter::EnumerateFaces(bent);
    for (std::size_t i = 0; i < before.size(); ++i) {
        ASSERT_FALSE(history.faces[i].empty()) << "face " << i;
        double total = 0.0;
        for (const int index : history.faces[i]) {
            total += after.at(static_cast<std::size_t>(index)).area;
        }
        if (before[i].surfaceType == FaceSurfaceType::Cylinder && before[i].centroid.x < -1.0) {
            EXPECT_NEAR(total, before[i].area, 1.0e-6);
            EXPECT_EQ(after.at(static_cast<std::size_t>(history.faces[i].front())).surfaceType, FaceSurfaceType::Cylinder);
        }
    }
}

TEST(BendPartTest, RoundedSheetAndRoundPost) {
    // Round the two upper long edges, which cross the zone, and the upright edges of the far end.
    Shape sheet = Sheet(40.0);
    std::vector<int> edges;
    for (const EdgeInfo& edge : KernelAdapter::EnumerateEdges(sheet)) {
        const bool isLong = std::abs(edge.end.x - edge.start.x) > 39.0 && edge.midpoint.z > 1.9;
        const bool isUpright = std::abs(edge.end.z - edge.start.z) > 1.9 && edge.midpoint.x > 9.0;
        if (isLong || isUpright) {
            edges.push_back(edge.index);
        }
    }
    ASSERT_EQ(edges.size(), 4U);
    const auto rounded = KernelAdapter::FilletEdges(sheet, edges, 1.0);
    ASSERT_TRUE(rounded.ok) << rounded.error;
    const Shape bent = Bent(rounded.value, Across(12.0, 60.0));
    ASSERT_FALSE(bent.IsNull());
    // Bending up shortens what lies above z = 0, so the body loses volume, but less than a plain sheet.
    EXPECT_LT(Volume(bent), Volume(rounded.value));
    EXPECT_GT(Volume(bent), BentVolume(rounded.value, 10.0 * 80.0, 1.0, 12.0));

    // A post on the outside of the bend gets wider towards its top.
    const auto post = KernelAdapter::MakeCylinder(3.0, 8.0, {{7.0, 20.0, -7.0}, {0.0, 0.0, 1.0}});
    const auto withPost = KernelAdapter::Boolean(Sheet(), post.value, BooleanOp::Fuse);
    ASSERT_TRUE(withPost.ok) << withPost.error;
    const Shape fanned = Bent(withPost.value, Across(10.0, 90.0));
    ASSERT_FALSE(fanned.IsNull());
    const double sheetPart = BentVolume(Sheet(), 5.0 * kPi * 80.0, 1.0, 10.0);
    EXPECT_NEAR(Volume(fanned), sheetPart + kPi * 9.0 * 7.0 * (10.0 + 3.5) / 10.0, 1.0e-5);

    // And one on the inside gets narrower.
    const auto inner = KernelAdapter::MakeCylinder(3.0, 6.0, {{7.0, 20.0, 1.0}, {0.0, 0.0, 1.0}});
    const auto withInner = KernelAdapter::Boolean(Sheet(), inner.value, BooleanOp::Fuse);
    ASSERT_TRUE(withInner.ok) << withInner.error;
    const Shape pinched = Bent(withInner.value, Across(10.0, 90.0));
    ASSERT_FALSE(pinched.IsNull());
    EXPECT_NEAR(Volume(pinched), sheetPart + kPi * 9.0 * 5.0 * (10.0 - 4.5) / 10.0, 1.0e-5);
}

TEST(BendPartTest, SlantedBendLineAndThickBody) {
    // A block with the line at 30 degrees to its edges. Its side walls become free-form faces.
    const Shape block = KernelAdapter::MakeBox(60.0, 30.0, 8.0, {-20.0, -15.0, -4.0}).value;
    BendSpec spec;
    spec.point = {5.0, 0.0, 0.0};
    spec.line = {std::sin(kPi / 6.0), std::cos(kPi / 6.0), 0.0};
    spec.up = {0.0, 0.0, 3.0};
    spec.radius = 20.0;
    spec.angleDegrees = 75.0;
    const auto bent = BendSolid(block, spec);
    ASSERT_TRUE(bent.ok) << bent.error;
    const ValidationReport report = KernelAdapter::Validate(bent.value);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
    EXPECT_TRUE(BRepCheck_Analyzer(OcctShape(bent.value), true).IsValid());
    // The neutral plane is the middle of the block, so the volume stays.
    EXPECT_NEAR(Volume(bent.value), Volume(block), 1.0e-5);
    EXPECT_GE(Count(bent.value, FaceSurfaceType::BSpline), 2);
}

TEST(BendPartTest, UnbentPartKeepsItsFacesAndEdges) {
    const Shape sheet = Sheet();
    TopologyHistory history;
    const Shape bent = Bent(sheet, Across(10.0, 90.0), &history);
    ASSERT_FALSE(bent.IsNull());
    const auto before = KernelAdapter::EnumerateFaces(sheet);
    const auto after = KernelAdapter::EnumerateFaces(bent);
    ASSERT_EQ(history.faces.size(), before.size());
    ASSERT_EQ(history.edges.size(), KernelAdapter::EnumerateEdges(sheet).size());
    std::vector<int> seen;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto& images = history.faces[i];
        seen.insert(seen.end(), images.begin(), images.end());
        if (std::abs(before[i].normal.x) > 0.9) {
            // The two ends are whole. The one at the start has not moved.
            ASSERT_EQ(images.size(), 1U);
            const FaceInfo& now = after.at(static_cast<std::size_t>(images.front()));
            EXPECT_NEAR(now.area, 80.0, 1.0e-9);
            if (before[i].normal.x < 0.0) {
                EXPECT_NEAR(now.centroid.x, -30.0, 1.0e-12);
                EXPECT_NEAR(now.normal.x, -1.0, 1.0e-12);
            } else {
                EXPECT_NEAR(now.normal.z, 1.0, 1.0e-9);
            }
        } else if (std::abs(before[i].normal.z) > 0.9) {
            // Top and bottom: a flat part before, a round part and a flat part behind.
            ASSERT_EQ(images.size(), 3U);
            EXPECT_EQ(after.at(static_cast<std::size_t>(images[0])).surfaceType, FaceSurfaceType::Plane);
        } else {
            ASSERT_EQ(images.size(), 1U); // The sides stay one flat face each
            EXPECT_EQ(after.at(static_cast<std::size_t>(images.front())).surfaceType, FaceSurfaceType::Plane);
        }
    }
    // Every face of the bent sheet comes from one of the sheet.
    std::sort(seen.begin(), seen.end());
    seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
    EXPECT_EQ(seen.size(), after.size());

    const auto edgesBefore = KernelAdapter::EnumerateEdges(sheet);
    const auto edgesAfter = KernelAdapter::EnumerateEdges(bent);
    for (std::size_t i = 0; i < edgesBefore.size(); ++i) {
        const auto& images = history.edges[i];
        ASSERT_FALSE(images.empty());
        double length = 0.0;
        for (const int index : images) {
            length += edgesAfter.at(static_cast<std::size_t>(index)).length;
        }
        const bool isLong = edgesBefore[i].length > 99.0;
        if (!isLong) {
            EXPECT_EQ(images.size(), 1U);
            EXPECT_NEAR(length, edgesBefore[i].length, 1.0e-9);
        } else {
            // Line, arc, line. The arc at the top is shorter by the thickness.
            ASSERT_EQ(images.size(), 3U);
            EXPECT_EQ(std::count_if(images.begin(), images.end(), [&](int index) {
                return edgesAfter.at(static_cast<std::size_t>(index)).curveType == EdgeCurveType::Circle;
            }), 1);
            EXPECT_NEAR(length, edgesBefore[i].midpoint.z > 1.0 ? 100.0 - kPi : 100.0, 1.0e-9);
        }
    }
}

TEST(BendPartTest, DividedFaceStaysDividedAndTheBodyStaysAsItWas) {
    // A line along the top face, which a user may have drawn to tell two halves apart.
    Shape sheet = Sheet();
    int top = -1;
    for (const FaceInfo& face : KernelAdapter::EnumerateFaces(sheet)) {
        if (face.normal.z > 0.9) {
            top = face.index;
        }
    }
    const auto line = KernelAdapter::MakeWireFromPoints({{-30.0, 15.0, 2.0}, {70.0, 15.0, 2.0}});
    const auto divided = KernelAdapter::SplitFaces(sheet, {top}, line.value);
    ASSERT_TRUE(divided.ok) << divided.error;
    ASSERT_EQ(KernelAdapter::EnumerateFaces(divided.value).size(), 7U);
    const std::string before = KernelAdapter::SerializeBrep(divided.value).value;

    TopologyHistory history;
    const Shape bent = Bent(divided.value, Across(10.0, 90.0), &history);
    ASSERT_FALSE(bent.IsNull());
    EXPECT_EQ(KernelAdapter::EnumerateFaces(bent).size(), 13U);
    const auto was = KernelAdapter::EnumerateFaces(divided.value);
    const auto now = KernelAdapter::EnumerateFaces(bent);
    for (std::size_t i = 0; i < was.size(); ++i) {
        if (was[i].normal.z > 0.9) {
            // 30 before the line, the arc of 4 pi on the inside, and the rest behind it.
            ASSERT_EQ(history.faces[i].size(), 3U);
            double area = 0.0;
            for (const int index : history.faces[i]) {
                area += now.at(static_cast<std::size_t>(index)).area;
            }
            EXPECT_NEAR(area, was[i].area / 100.0 * (100.0 - kPi), 1.0e-6);
        }
    }
    EXPECT_TRUE(KernelAdapter::SerializeBrep(divided.value).value == before);
}

TEST(BendPartTest, FullTurnMakesARing) {
    // A bar as long as the circle of its neutral plane: its two ends meet and go.
    const Shape bar = KernelAdapter::MakeBox(20.0 * kPi, 40.0, 2.0).value;
    TopologyHistory history;
    const auto ring = BendSolid(bar, Across(10.0, 360.0), &history);
    ASSERT_TRUE(ring.ok) << ring.error;
    const ValidationReport report = KernelAdapter::Validate(ring.value);
    EXPECT_TRUE(report.isValid) << report.message;
    EXPECT_EQ(report.solidCount, 1);
    EXPECT_TRUE(BRepCheck_Analyzer(OcctShape(ring.value), true).IsValid());
    EXPECT_NEAR(Volume(ring.value), kPi * (100.0 - 64.0) * 40.0, 1.0e-6);
    EXPECT_EQ(Count(ring.value, FaceSurfaceType::Plane), 4); // Each side in two halves
    EXPECT_EQ(Count(ring.value, FaceSurfaceType::Cylinder), 4);
    const BoundingBox box = KernelAdapter::ComputeBoundingBox(ring.value).value;
    EXPECT_NEAR(box.SizeX(), 20.0, 1.0e-6);
    EXPECT_NEAR(box.SizeZ(), 20.0, 1.0e-6);
    const auto faces = KernelAdapter::EnumerateFaces(bar);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        EXPECT_EQ(history.faces[i].empty(), std::abs(faces[i].normal.x) > 0.9) << "face " << i;
    }

    // A shorter bar leaves a gap, and a longer one would run into its own start.
    const Shape open = Bent(KernelAdapter::MakeBox(50.0, 40.0, 2.0).value, Across(10.0, 360.0));
    ASSERT_FALSE(open.IsNull());
    EXPECT_NEAR(Volume(open), 50.0 * 80.0 * 0.9, 1.0e-6);
    EXPECT_FALSE(BendSolid(KernelAdapter::MakeBox(70.0, 40.0, 2.0).value, Across(10.0, 360.0)).ok);
}

TEST(BendPartTest, BentBodyCanBeCutAndRounded) {
    Shape sheet = Drilled(Sheet(), 8.0, 20.0, 5.0);
    const Shape bent = Bent(sheet, Across(10.0, 90.0));
    ASSERT_FALSE(bent.IsNull());

    // A slot through the bend, the hole in it and the upright part.
    const Shape slot = KernelAdapter::MakeBox(30.0, 6.0, 60.0, {-5.0, 14.0, -5.0}).value;
    const auto cut = KernelAdapter::Boolean(bent, slot, BooleanOp::Cut);
    ASSERT_TRUE(cut.ok) << cut.error;
    EXPECT_TRUE(KernelAdapter::Validate(cut.value).isValid);
    EXPECT_LT(Volume(cut.value), Volume(bent) - 100.0);
    EXPECT_GT(Volume(cut.value), Volume(bent) - 2.0 * 6.0 * 70.0);

    // Round the four edges of the free end, and the two arcs on the inside of the bend.
    std::vector<int> edges;
    for (const EdgeInfo& edge : KernelAdapter::EnumerateEdges(bent)) {
        const bool isAtEnd = edge.midpoint.z > 64.0 && edge.curveType == EdgeCurveType::Line;
        const bool isInnerArc = edge.curveType == EdgeCurveType::Circle && std::abs(edge.radius - 8.0) < 1.0e-6 &&
                                std::abs(edge.length - 4.0 * kPi) < 1.0e-6;
        if (isAtEnd || isInnerArc) {
            edges.push_back(edge.index);
        }
    }
    ASSERT_EQ(edges.size(), 6U);
    const auto rounded = KernelAdapter::FilletEdges(bent, edges, 0.5);
    ASSERT_TRUE(rounded.ok) << rounded.error;
    EXPECT_TRUE(KernelAdapter::Validate(rounded.value).isValid);
    EXPECT_LT(Volume(rounded.value), Volume(bent));

    // The edge of the bent hole, which is a free-form curve.
    std::vector<int> rim;
    for (const EdgeInfo& edge : KernelAdapter::EnumerateEdges(bent)) {
        if (edge.closed && edge.curveType == EdgeCurveType::Other) {
            rim.push_back(edge.index);
        }
    }
    ASSERT_EQ(rim.size(), 2U);
    const auto eased = KernelAdapter::FilletEdges(bent, rim, 0.4);
    ASSERT_TRUE(eased.ok) << eased.error;
    EXPECT_TRUE(KernelAdapter::Validate(eased.value).isValid);
    EXPECT_LT(Volume(eased.value), Volume(bent));
}

TEST(BendPartTest, RefusesWhatCannotBeBent) {
    const Shape sheet = Sheet();
    const auto refused = [&](const Shape& body, const BendSpec& spec) {
        const auto bent = BendSolid(body, spec);
        EXPECT_FALSE(bent.ok);
        return bent.error;
    };
    EXPECT_NE(refused(sheet, Across(10.0, 0.0)).find("angle"), std::string::npos);
    EXPECT_NE(refused(sheet, Across(10.0, 361.0)).find("angle"), std::string::npos);
    EXPECT_NE(refused(sheet, Across(10.0, -400.0)).find("angle"), std::string::npos);
    EXPECT_NE(refused(sheet, Across(0.0, 90.0)).find("radius"), std::string::npos);
    EXPECT_NE(refused(sheet, Across(-3.0, 90.0)).find("radius"), std::string::npos);
    EXPECT_FALSE(refused({}, Across()).empty());

    // The sheet is 2 thick above the neutral plane: a radius of 2 would squeeze its top to a line.
    EXPECT_NE(refused(sheet, Across(2.0, 90.0)).find("axis"), std::string::npos);
    EXPECT_NE(refused(sheet, Across(1.5, 90.0)).find("axis"), std::string::npos);
    EXPECT_TRUE(BendSolid(sheet, Across(2.1, 90.0)).ok);
    // Bent down, the same sheet lies on the outside.
    EXPECT_TRUE(BendSolid(sheet, Across(1.5, -90.0)).ok);

    // Three quarters of a turn bring the rest down through the start of the sheet.
    EXPECT_NE(refused(sheet, Across(4.0, 270.0, {30.0, 0.0, 0.0})).find("itself"), std::string::npos);
    // A full turn lays the zone into the start.
    EXPECT_NE(refused(sheet, Across(4.0, 360.0)).find("itself"), std::string::npos);

    // The line lies beyond the sheet, or the sheet lies on the side that stays.
    EXPECT_NE(refused(sheet, Across(10.0, 90.0, {200.0, 0.0, 0.0})).find("Nothing"), std::string::npos);
    BendSpec away = Across(10.0, 90.0, {-40.0, 0.0, 0.0});
    away.otherSide = true;
    EXPECT_NE(refused(sheet, away).find("Nothing"), std::string::npos);

    BendSpec along = Across();
    along.up = {0.0, 2.0, 0.0};
    EXPECT_FALSE(refused(sheet, along).empty());
    along.line = {};
    EXPECT_FALSE(refused(sheet, along).empty());
}

} // namespace
