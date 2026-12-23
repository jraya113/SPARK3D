// Forms from sketches, and the changes that fit a form to other geometry or keep parts of it.
#include "spark3d/document/document_file.hpp"
#include "spark3d/freeform/cage_edit.hpp"
#include "spark3d/freeform/cage_sections.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/section_match.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/bridge_curve.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

using namespace spark3d;
using namespace spark3d::freeform;
using kernel::KernelAdapter;
using kernel::Vec3;

namespace {

constexpr double kPi = std::numbers::pi;

kernel::Shape BodyOf(const kernel::Result<Cage>& cage) {
    EXPECT_TRUE(cage) << cage.error;
    if (!cage) {
        return {};
    }
    const auto shape = ShapeOf(cage.value);
    EXPECT_TRUE(shape) << shape.error;
    return shape.value.shape;
}

double Volume(const kernel::Result<Cage>& cage) {
    return KernelAdapter::ComputeVolume(BodyOf(cage)).value;
}

kernel::BoundingBox Box(const kernel::Result<Cage>& cage) {
    return KernelAdapter::ComputeBoundingBox(BodyOf(cage)).value;
}

/// The part of a cage whose middle is closest to a place.
double Away(const Cage& cage, const auto& points, const Vec3& to) {
    Vec3 sum{};
    double count = 0.0;
    for (const int p : points) {
        const auto& at = cage.points[static_cast<std::size_t>(p)];
        sum = {sum.x + at.x, sum.y + at.y, sum.z + at.z};
        count += 1.0;
    }
    return std::hypot(sum.x / count - to.x, sum.y / count - to.y, sum.z / count - to.z);
}

int FaceAt(const Cage& cage, const Vec3& to) {
    const auto best = std::min_element(cage.faces.begin(), cage.faces.end(),
                                       [&](const auto& a, const auto& b) { return Away(cage, a, to) < Away(cage, b, to); });
    return static_cast<int>(best - cage.faces.begin());
}

CageEdge EdgeAt(const Cage& cage, const Vec3& to) {
    const auto edges = EdgesOf(cage);
    return *std::min_element(edges.begin(), edges.end(), [&](const auto& a, const auto& b) { return Away(cage, a, to) < Away(cage, b, to); });
}

CageEdit Act(CageAction action, std::vector<int> faces, std::vector<CageEdge> edges = {}) {
    CageEdit edit;
    edit.action = action;
    edit.selection = {std::move(faces), std::move(edges)};
    return edit;
}

kernel::ProfileCurve Straight(double u, double v, double toU, double toV) {
    kernel::ProfileCurve c;
    c.kind = kernel::SketchCurveKind::Line;
    c.points = {{u, v}, {toU, toV}};
    return c;
}

kernel::Shape Outline(const std::vector<kernel::Vec2>& corners, bool closed, const kernel::Plane3& plane = {}) {
    std::vector<kernel::ProfileCurve> curves;
    for (std::size_t i = 0; i + (closed ? 0 : 1) < corners.size(); ++i) {
        const auto& to = corners[(i + 1) % corners.size()];
        curves.push_back(Straight(corners[i].u, corners[i].v, to.u, to.v));
    }
    const auto path = kernel::MakePath(curves, plane);
    EXPECT_TRUE(path) << path.error;
    return path.value;
}

kernel::Shape Circle(double radius, const kernel::Plane3& plane = {}, double u = 0.0, double v = 0.0) {
    kernel::ProfileCurve c;
    c.kind = kernel::SketchCurveKind::Circle;
    c.points = {{u, v}};
    c.radius = radius;
    const auto path = kernel::MakePath({c}, plane);
    EXPECT_TRUE(path) << path.error;
    return path.value;
}

/// The edge of a body whose middle is closest to a place.
int BodyEdgeAt(const kernel::Shape& body, const Vec3& to) {
    int best = 0;
    double least = 1e99;
    for (const auto& e : KernelAdapter::EnumerateEdges(body)) {
        const double away = std::hypot(e.midpoint.x - to.x, e.midpoint.y - to.y, e.midpoint.z - to.z);
        if (away < least) {
            least = away;
            best = e.index;
        }
    }
    return best;
}

} // namespace

TEST(FormFromSketchTest, ExtrusionKeepsCornersAndGoesThroughCircles) {
    const auto block = FormFromExtrusion(Outline({{0, 0}, {40, 0}, {40, 20}, {0, 20}}, true), {0, 0, 10}, {8, 2, true});
    EXPECT_NEAR(Volume(block), 40.0 * 20 * 10, 1e-3) << "a box stays a box, with sharp edges";
    EXPECT_TRUE(IsClosed(block.value));

    const auto tube = FormFromExtrusion(Circle(10), {0, 0, 30}, {12, 2, false});
    EXPECT_FALSE(IsClosed(tube.value));
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(BodyOf(tube)).value, 2 * kPi * 10 * 30, 1.0);
    const auto rod = FormFromExtrusion(Circle(10), {0, 0, -30}, {12, 2, true});
    EXPECT_NEAR(Volume(rod) / (kPi * 100 * 30), 1.0, 0.001);

    const auto wall = FormFromExtrusion(Outline({{0, 0}, {10, 0}, {10, 10}}, false), {0, 0, 5}, {4, 1, true});
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(BodyOf(wall)).value, 100.0, 1e-6);
    EXPECT_FALSE(FormFromExtrusion(Circle(10), {0, 0, 0}, {}));
    EXPECT_FALSE(FormFromExtrusion(Circle(10), {0, 0, 5}, {0, 1, true}));
    EXPECT_FALSE(FormFromExtrusion(Circle(10), {0, 0, 5}, {8, 99, true}));
}

TEST(FormFromSketchTest, RevolutionClosesOnTheAxisAndAroundIt) {
    const kernel::Axis3 upright{{0, 0, 0}, {0, 0, 1}};
    const kernel::Plane3 front{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    const auto ring = FormFromRevolution(Circle(5, front, 20, 0), upright, 360, {8, 12, true});
    EXPECT_TRUE(IsClosed(ring.value));
    EXPECT_NEAR(Volume(ring) / (2 * kPi * 20 * kPi * 25), 1.0, 0.01);
    const auto part = FormFromRevolution(Circle(5, front, 20, 0), upright, 90, {8, 4, true});
    EXPECT_NEAR(Volume(part) / (0.5 * kPi * 20 * kPi * 25), 1.0, 0.01);

    // A cone with its tip on the axis, and a flat end that begins there
    const auto cone = FormFromRevolution(Outline({{0, 0}, {10, 0}, {0, 20}}, false, front), upright, 360, {6, 12, true});
    EXPECT_TRUE(IsClosed(cone.value));
    EXPECT_NEAR(Volume(cone) / (kPi * 100 * 20 / 3), 1.0, 0.03);
    // The same with a line along the axis
    const auto closed = FormFromRevolution(Outline({{0, 0}, {10, 0}, {0, 20}}, true, front), upright, 360, {6, 12, true});
    EXPECT_TRUE(IsClosed(closed.value));
    EXPECT_NEAR(Volume(closed), Volume(cone), 0.05 * Volume(cone));
    EXPECT_FALSE(FormFromRevolution(Circle(5, front, 2, 0), upright, 360, {})) << "the outline crosses the axis";
}

TEST(FormFromSketchTest, SweepFollowsItsPath) {
    const kernel::Plane3 front{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    const kernel::Plane3 atStart{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
    kernel::ProfileCurve bend; // A quarter of a circle that ends at the outline
    bend.kind = kernel::SketchCurveKind::Arc;
    bend.points = {{40, 0}, {40, 40}, {0, 0}};
    const auto path = kernel::MakePath({bend}, front);
    ASSERT_TRUE(path) << path.error;
    const auto pipe = FormFromSweep(Circle(5, atStart), path.value, {8, 6, true});
    EXPECT_TRUE(IsClosed(pipe.value));
    EXPECT_NEAR(Volume(pipe) / (kPi * 25 * 0.5 * kPi * 40), 1.0, 0.02);

    const auto ring = FormFromSweep(Circle(4, front, 30, 0), Circle(30), {8, 12, true});
    EXPECT_TRUE(IsClosed(ring.value));
    EXPECT_NEAR(Volume(ring) / (2 * kPi * 30 * kPi * 16), 1.0, 0.01);
}

TEST(FormFromSketchTest, LoftJoinsMatchingCorners) {
    const auto at = [](double z) { return kernel::Plane3{{0, 0, z}, {0, 0, 1}, {1, 0, 0}}; };
    // The second outline begins at another corner and runs the other way.
    const auto prism = FormFromLoft({Outline({{-20, -10}, {20, -10}, {20, 10}, {-20, 10}}, true, at(0)),
                                     Outline({{20, 10}, {20, -10}, {-20, -10}, {-20, 10}}, true, at(30))},
                                    {8, 2, true});
    EXPECT_NEAR(Volume(prism), 40.0 * 20 * 30, 1e-3);
    const auto vase = FormFromLoft({Circle(10, at(0)), Circle(20, at(20)), Circle(8, at(50))}, {8, 2, true});
    EXPECT_TRUE(IsClosed(vase.value));
    EXPECT_NEAR(Box(vase).SizeX(), 40.0, 1.5);
    EXPECT_NEAR(Box(vase).SizeZ(), 50.0, 0.01);
    const auto mixed = FormFromLoft({Circle(10, at(0)), Outline({{-10, -10}, {10, -10}, {10, 10}, {-10, 10}}, true, at(20))}, {8, 1, true});
    EXPECT_GT(Volume(mixed), 300.0 * 20);
    EXPECT_FALSE(FormFromLoft({Circle(10)}, {}));
    EXPECT_FALSE(FormFromLoft({Circle(10), Outline({{0, 0}, {9, 0}}, false, at(5))}, {}));
}

TEST(FormToolsTest, DividingChosenFacesKeepsTheSurface) {
    const auto cage = MakeBox(30, 30, 30, {3, 3, 3}).value;
    const double before = Volume(MakeBox(30, 30, 30, {3, 3, 3}));
    const int top = FaceAt(cage, {0, 0, 30});
    const auto finer = Edit(cage, Act(CageAction::Refine, {top}));
    ASSERT_TRUE(finer) << finer.error;
    EXPECT_EQ(finer.value.faces.size(), cage.faces.size() + 3);
    EXPECT_NEAR(Volume(finer), before, 1e-3 * before);
    EXPECT_LT(LargestKink(finer.value), 0.5);
    EXPECT_EQ(Edit(cage, Act(CageAction::Refine, {})).value.faces.size(), 4 * cage.faces.size());
}

TEST(FormToolsTest, EdgesAreJoinedWithinTheirFaces) {
    const auto cage = MakePlane(30, 30, {3, 3, 1}).value;
    auto edit = Act(CageAction::InsertLoop, {}, {EdgeAt(cage, {-5, 0, 0}), EdgeAt(cage, {5, 0, 0})});
    edit.wholeRow = false;
    edit.position = 0.25;
    const auto cut = Edit(cage, edit);
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_EQ(cut.value.faces.size(), 10u) << "only the face between both edges is cut";
    const auto& p = cut.value.points[cut.value.points.size() - 2];
    const auto& q = cut.value.points.back();
    EXPECT_NEAR(p.y, q.y, 1e-9) << "both edges are cut at the same height";
    edit.wholeRow = true;
    EXPECT_EQ(Edit(cage, edit).value.faces.size(), 12u);
}

TEST(FormToolsTest, EdgesSlideFlattenAndStraighten) {
    const auto cage = MakePlane(30, 30, {3, 3, 1}).value;
    auto edit = Act(CageAction::Slide, {}, {EdgeAt(cage, {-5, 0, 0}), EdgeAt(cage, {-5, 10, 0}), EdgeAt(cage, {-5, -10, 0})});
    edit.position = 0.5;
    const auto there = Edit(cage, edit);
    edit.position = -0.5;
    const auto back = Edit(cage, edit);
    ASSERT_TRUE(there && back);
    const auto x = [&](const Cage& c) { return c.points[static_cast<std::size_t>(edit.selection.edges[0][0])].x; };
    EXPECT_NEAR(std::abs(x(there.value) - x(cage)), 5.0, 1e-9);
    EXPECT_NEAR(x(there.value) - x(cage), x(cage) - x(back.value), 1e-9);
    edit = Act(CageAction::Slide, {}, {EdgeAt(cage, {-15, 0, 0})});
    edit.position = 0.5;
    const bool first = static_cast<bool>(Edit(cage, edit));
    edit.position = -0.5;
    EXPECT_NE(first, static_cast<bool>(Edit(cage, edit))) << "an open edge has only one side";

    auto rough = cage;
    for (std::size_t i = 0; i < rough.points.size(); ++i) {
        rough.points[i].z = 0.3 * static_cast<double>((i * 7) % 5);
    }
    std::vector<int> all(rough.faces.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = static_cast<int>(i);
    }
    const auto flat = Edit(rough, Act(CageAction::Flatten, all));
    ASSERT_TRUE(flat);
    EXPECT_EQ(KernelAdapter::EnumerateFaces(BodyOf(flat)).front().surfaceType, kernel::FaceSurfaceType::Plane);
    std::vector<CageEdge> row;
    for (const double y : {-10.0, 0.0, 10.0}) {
        row.push_back(EdgeAt(cage, {-5, y, 0}));
    }
    const auto straight = Edit(rough, Act(CageAction::Straighten, {}, row));
    ASSERT_TRUE(straight) << straight.error;
    EXPECT_FALSE(Edit(rough, Act(CageAction::Straighten, {}, {row[0]})));
    const auto ball = MakeSphere(10).value;
    all.resize(ball.faces.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = static_cast<int>(i);
    }
    EXPECT_FALSE(Edit(ball, Act(CageAction::Flatten, all))) << "it faces all ways";
}

TEST(FormToolsTest, FacesArePulledToASurface) {
    const auto cage = MakePlane(20, 20, {4, 4, 1}).value;
    std::vector<int> all(cage.faces.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = static_cast<int>(i);
    }
    auto edit = Act(CageAction::PullTo, all);
    EXPECT_FALSE(Edit(cage, edit)) << "nothing to pull to";
    edit.target = KernelAdapter::MakeSphere(50, {0, 0, -52}).value;
    const auto pulled = Edit(cage, edit);
    ASSERT_TRUE(pulled) << pulled.error;
    const auto body = BodyOf(pulled);
    for (const auto& f : KernelAdapter::EnumerateFaces(body)) {
        EXPECT_NEAR(std::hypot(f.centroid.x, f.centroid.y, f.centroid.z + 52), 50.0, 0.1);
    }
}

TEST(FormToolsTest, OpenEdgesMatchABodyWithoutAKink) {
    // A sheet beside the upper edge of a cone, and a tube over the end of another one
    const auto cone = KernelAdapter::MakeCone(20, 12, 20).value;
    const auto rim = BodyEdgeAt(cone, {-12, 0, 20});
    const auto side = [&]() {
        for (const auto& f : KernelAdapter::EnumerateFaces(cone)) {
            if (f.surfaceType == kernel::FaceSurfaceType::Cone) {
                return KernelAdapter::GetFaceSubShape(cone, f.index).value;
            }
        }
        return kernel::Shape{};
    }();
    const auto cage = FormFromExtrusion(Circle(15, {{0, 0, 24}, {0, 0, 1}, {1, 0, 0}}), {0, 0, 20}, {12, 3, false}).value;
    std::vector<CageEdge> open;
    for (const auto& e : EdgesOf(cage)) {
        const auto z = [&](int p) { return cage.points[static_cast<std::size_t>(p)].z; };
        if (z(e[0]) < 24.1 && z(e[1]) < 24.1) {
            open.push_back(e);
        }
    }
    ASSERT_EQ(open.size(), 12u);
    auto edit = Act(CageAction::Match, {}, open);
    edit.target = KernelAdapter::GetEdgeSubShape(cone, rim).value;
    const auto matched = Edit(cage, edit);
    ASSERT_TRUE(matched) << matched.error;
    EXPECT_LT(LargestGap(matched.value, open, edit.target), 0.01);
    EXPECT_GT(LargestGap(cage, open, edit.target), 2.0);

    edit.targetFace = side;
    const auto smooth = Edit(cage, edit);
    ASSERT_TRUE(smooth) << smooth.error;
    EXPECT_LT(LargestGap(smooth.value, open, edit.target), 0.01);
    // Next to the edge, the tube narrows as the cone does: 8 to the side for 20 up.
    const auto tube = BodyOf(smooth);
    int checked = 0;
    for (const auto& e : KernelAdapter::EnumerateEdges(tube)) {
        if ((e.start.z < 20.1) == (e.end.z < 20.1)) {
            continue;
        }
        const auto line = kernel::EdgeAsLine(tube, e.index);
        ASSERT_TRUE(line) << line.error;
        const bool upwards = e.start.z < e.end.z;
        const auto from = kernel::PointOnOutline(line.value, upwards ? 0.0 : 1.0).value;
        const auto to = kernel::PointOnOutline(line.value, upwards ? 0.002 : 0.998).value;
        EXPECT_NEAR((std::hypot(to.x, to.y) - std::hypot(from.x, from.y)) / (to.z - from.z), -0.4, 0.02);
        ++checked;
    }
    EXPECT_GE(checked, 12);
    EXPECT_FALSE(Edit(cage, Act(CageAction::Match, {}, open)));
    edit.target = KernelAdapter::GetEdgeSubShape(KernelAdapter::MakeBox(10, 10, 10).value, 0).value;
    EXPECT_FALSE(Edit(cage, edit)) << "a straight edge does not go all the way around";
}

TEST(FormToolsTest, FrozenPartsStayAsTheyAre) {
    const auto cage = MakeBox(40, 40, 40, {4, 4, 4}).value;
    const int top = FaceAt(cage, {5, 5, 40});
    const auto frozen = Edit(cage, Act(CageAction::Freeze, {top}));
    ASSERT_TRUE(frozen) << frozen.error;
    EXPECT_EQ(frozen.value.frozen.size(), 16u) << "the points of the face and of all faces around it";
    auto edit = Act(CageAction::Move, {top});
    edit.alongNormal = 5;
    EXPECT_FALSE(Edit(frozen.value, edit));
    edit.action = CageAction::Extrude;
    EXPECT_FALSE(Edit(frozen.value, edit));
    EXPECT_FALSE(Edit(frozen.value, Act(CageAction::Delete, {top})));
    EXPECT_FALSE(Edit(frozen.value, Act(CageAction::Refine, {top})));
    // The far side still changes, and what is frozen stays frozen when other faces go away.
    const auto opened = Edit(frozen.value, Act(CageAction::Delete, {FaceAt(cage, {5, 5, 0})}));
    ASSERT_TRUE(opened) << opened.error;
    EXPECT_EQ(opened.value.frozen.size(), 16u);
    EXPECT_FALSE(Edit(opened.value, Act(CageAction::Delete, {FaceAt(opened.value, {5, 5, 40})})));
    EXPECT_EQ(Edit(frozen.value, Act(CageAction::Refine, {})).value.frozen.size(), 49u);
    EXPECT_TRUE(Edit(frozen.value, Act(CageAction::Unfreeze, {})).value.frozen.empty());
    EXPECT_FALSE(Edit(cage, Act(CageAction::Unfreeze, {})));
}

TEST(FormToolsTest, SymmetryLastsThroughEveryChange) {
    auto cage = MakeBox(40, 30, 20, {4, 3, 2}).value;
    auto edit = Act(CageAction::Symmetry, {});
    edit.mirror = kernel::Plane3{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const auto alike = Edit(cage, edit);
    ASSERT_TRUE(alike) << alike.error;
    ASSERT_TRUE(alike.value.symmetry);
    EXPECT_EQ(alike.value.faces, cage.faces) << "both sides are alike already";

    auto pull = Act(CageAction::Extrude, {FaceAt(cage, {20, 0, 5})});
    pull.alongNormal = 10;
    const auto pulled = Edit(alike.value, pull);
    ASSERT_TRUE(pulled) << pulled.error;
    EXPECT_TRUE(pulled.value.symmetry);
    const auto box = Box(pulled);
    EXPECT_NEAR(box.min.x, -box.max.x, 1e-6);
    EXPECT_GT(box.max.x, 22.0);
    // A loop through an edge across the plane is cut on both sides.
    auto loop = Act(CageAction::InsertLoop, {}, {EdgeAt(MakeBox(40, 30, 20, {3, 1, 1}).value, {0, 15, 20})});
    loop.position = 0.3;
    auto odd = MakeBox(40, 30, 20, {3, 1, 1}).value;
    odd.symmetry = edit.mirror;
    const auto cut = Edit(odd, loop);
    ASSERT_TRUE(cut) << cut.error;
    EXPECT_EQ(cut.value.faces.size(), odd.faces.size() + 8);

    // A form that is not alike gets a copy of one side.
    pull.selection.faces = {FaceAt(cage, {20, 0, 5})};
    const auto lopsided = Edit(cage, pull).value;
    const auto wide = Edit(lopsided, edit);
    ASSERT_TRUE(wide) << wide.error;
    EXPECT_GT(Box(wide).SizeX(), 44.0);
    edit.keepOtherSide = true;
    EXPECT_NEAR(Box(Edit(lopsided, edit)).SizeX(), 40.0, 0.5);
    edit.keepOtherSide = false;
    edit.mirror->origin.x = 3.0; // Through the faces
    const auto shifted = Edit(cage, edit);
    ASSERT_TRUE(shifted) << shifted.error;
    EXPECT_NEAR(Box(shifted).SizeX(), 34.0, 0.7);
    EXPECT_TRUE(IsClosed(shifted.value));
    edit.mirror->origin.x = 1.0; // Close to points of the form, which go onto the plane
    EXPECT_EQ(Edit(cage, edit).value.faces.size(), cage.faces.size());
    edit.mirror->origin.x = 300.0;
    EXPECT_FALSE(Edit(cage, edit));

    // Both are saved with the document.
    auto kept = Edit(pulled.value, Act(CageAction::Freeze, {FaceAt(pulled.value, {5, 0, 20})})).value;
    const auto read = document::ParseCage(document::SerializeCage(kept));
    ASSERT_TRUE(read) << read.error;
    EXPECT_TRUE(read.value == kept);
    EXPECT_FALSE(Edit(kept, Act(CageAction::Symmetry, {})).value.symmetry);
    EXPECT_FALSE(Edit(cage, Act(CageAction::Symmetry, {})));
}
