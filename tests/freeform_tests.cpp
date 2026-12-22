// Cages, their smooth surfaces, and the changes that a person can make to them.
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/freeform/cage_edit.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

using namespace spark3d;
using namespace spark3d::freeform;
using kernel::KernelAdapter;
using kernel::Vec3;

namespace {

/// The smooth body of a cage. Fails the test when there is none.
CageShape Body(const kernel::Result<Cage>& cage) {
    EXPECT_TRUE(cage) << cage.error;
    auto shape = ShapeOf(cage.value);
    EXPECT_TRUE(shape) << shape.error;
    EXPECT_EQ(shape.value.faces.size(), static_cast<std::size_t>(KernelAdapter::Validate(shape.value.shape).faceCount));
    return shape.value;
}

double Volume(const CageShape& body) {
    return KernelAdapter::ComputeVolume(body.shape).value;
}

kernel::BoundingBox Box(const CageShape& body) {
    return KernelAdapter::ComputeBoundingBox(body.shape).value;
}

/// The face whose points have the highest middle in a direction.
int FaceTowards(const Cage& cage, const Vec3& to) {
    int best = 0;
    double most = -1e99;
    for (std::size_t f = 0; f < cage.faces.size(); ++f) {
        double sum = 0.0;
        for (const int p : cage.faces[f]) {
            const auto& at = cage.points[static_cast<std::size_t>(p)];
            sum += (at.x * to.x + at.y * to.y + at.z * to.z) / static_cast<double>(cage.faces[f].size());
        }
        if (sum > most + 1e-9) {
            most = sum;
            best = static_cast<int>(f);
        }
    }
    return best;
}

CageEdit Act(CageAction action, std::vector<int> faces, std::vector<CageEdge> edges = {}) {
    CageEdit edit;
    edit.action = action;
    edit.selection = {std::move(faces), std::move(edges)};
    return edit;
}

} // namespace

TEST(FreeformTest, FirstFormsHaveTheSizeThatWasAskedFor) {
    const auto box = Body(MakeBox(40, 30, 20, {2, 2, 2}));
    EXPECT_NEAR(Box(box).SizeX(), 40.0, 0.05);
    EXPECT_NEAR(Box(box).SizeY(), 30.0, 0.05);
    EXPECT_NEAR(Box(box).min.z, 0.0, 0.05);
    EXPECT_NEAR(Box(box).max.z, 20.0, 0.05);
    EXPECT_GT(Volume(box), 0.5 * 40 * 30 * 20);
    EXPECT_LT(Volume(box), 40.0 * 30 * 20);

    const double pi = std::numbers::pi;
    EXPECT_NEAR(Volume(Body(MakeSphere(10))) / (4.0 / 3.0 * pi * 1000.0), 1.0, 0.02);
    EXPECT_NEAR(Volume(Body(MakeCylinder(10, 30, true, {8, 2, 1}))) / (pi * 100.0 * 30.0), 1.0, 0.01);
    EXPECT_NEAR(Volume(Body(MakeTorus(30, 10, {8, 6, 1}))) / (2.0 * pi * pi * 30.0 * 100.0), 1.0, 0.03);
    const auto rounded = Body(MakeCylinder(10, 30, false, {8, 3, 1}));
    EXPECT_NEAR(Box(rounded).SizeZ(), 30.0, 0.05);
    EXPECT_LT(Volume(rounded), pi * 100.0 * 30.0);

    const auto sheet = Body(MakePlane(40, 20, {3, 2, 1}));
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(sheet.shape).value, 800.0, 1e-6);
    EXPECT_EQ(sheet.faces.size(), 6u) << "one for each face of the cage";

    EXPECT_FALSE(MakeBox(0, 1, 1, {}));
    EXPECT_FALSE(MakeBox(1, 1, 1, {0, 1, 1}));
    EXPECT_FALSE(MakeTorus(5, 5, {8, 8, 1}));
}

TEST(FreeformTest, NeighborsMeetWithoutAGapOrAnEdge) {
    // A cube has only points where three faces meet, the hardest case.
    for (const auto& cage : {MakeBox(20, 20, 20, {1, 1, 1}), MakeBox(40, 30, 20, {2, 3, 2}), MakeSphere(10), MakeTorus(30, 10, {8, 6, 1})}) {
        const auto body = Body(cage);
        const auto report = KernelAdapter::Validate(body.shape);
        EXPECT_TRUE(report.isValid) << report.message;
        EXPECT_EQ(report.solidCount, 1);
        EXPECT_LT(LargestKink(cage.value), 0.01) << "degrees between the faces at an edge";
    }
}

TEST(FreeformTest, FacesAndEdgesKnowTheirPlaceInTheCage) {
    const auto cage = MakeBox(40, 30, 20, {2, 2, 2}).value;
    const auto body = Body(MakeBox(40, 30, 20, {2, 2, 2}));
    const auto edges = EdgesOf(cage);
    std::vector<int> onFace(cage.faces.size());
    for (const int f : body.faces) {
        ++onFace.at(static_cast<std::size_t>(f));
    }
    EXPECT_EQ(std::count(onFace.begin(), onFace.end(), 4), static_cast<std::ptrdiff_t>(cage.faces.size()));
    std::vector<int> onEdge(edges.size());
    for (const int e : body.edges) {
        if (e >= 0) {
            ++onEdge.at(static_cast<std::size_t>(e));
        }
    }
    EXPECT_EQ(std::count(onEdge.begin(), onEdge.end(), 2), static_cast<std::ptrdiff_t>(edges.size()));
}

TEST(FreeformTest, MovingAndPullingOutFaces) {
    const auto cage = MakeBox(20, 20, 20, {3, 3, 3}).value;
    const double before = Volume(Body(MakeBox(20, 20, 20, {3, 3, 3})));
    const int top = FaceTowards(cage, {0.01, 0.01, 1});
    auto edit = Act(CageAction::Move, {top});
    edit.offset = {0, 0, 5};
    EXPECT_GT(Volume(Body(Edit(cage, edit))), before);
    edit.offset = {};
    edit.alongNormal = -5;
    EXPECT_LT(Volume(Body(Edit(cage, edit))), before);

    edit = Act(CageAction::Extrude, {top});
    edit.alongNormal = 10;
    const auto pulled = Edit(cage, edit);
    ASSERT_TRUE(pulled) << pulled.error;
    EXPECT_EQ(pulled.value.faces.size(), cage.faces.size() + 4);
    EXPECT_GT(Box(Body(pulled)).max.z, 25.0);

    std::vector<int> all;
    for (std::size_t f = 0; f < cage.faces.size(); ++f) {
        all.push_back(static_cast<int>(f));
    }
    EXPECT_FALSE(Edit(cage, Act(CageAction::Extrude, all)));
    // Turning everything around the upright axis changes nothing but the place.
    edit = Act(CageAction::Move, all);
    edit.turnDegrees = {0, 0, 90};
    EXPECT_NEAR(Volume(Body(Edit(cage, edit))), before, 1e-3);
    edit.turnDegrees = {};
    edit.scale = 2.0;
    EXPECT_NEAR(Volume(Body(Edit(cage, edit))), 8.0 * before, 1e-2);
}

TEST(FreeformTest, BothSidesOfAMirrorChange) {
    const auto cage = MakeBox(20, 20, 20, {2, 2, 2}).value;
    auto edit = Act(CageAction::Extrude, {FaceTowards(cage, {1, 0.1, 0.1})});
    edit.alongNormal = 5;
    edit.mirror = kernel::Plane3{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const auto both = Edit(cage, edit);
    ASSERT_TRUE(both) << both.error;
    EXPECT_EQ(both.value.faces.size(), cage.faces.size() + 8);
    const auto box = Box(Body(both));
    EXPECT_NEAR(box.min.x, -box.max.x, 1e-6);
    edit.mirror->origin = {3, 0, 0};
    EXPECT_FALSE(Edit(cage, edit)) << "nothing matches there";

    // Two faces beside the plane stay together.
    edit = Act(CageAction::Extrude, {FaceTowards(cage, {0.1, 0.1, 1})});
    edit.offset = {4, 0, 5};
    edit.mirror = kernel::Plane3{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const auto beside = Edit(cage, edit);
    ASSERT_TRUE(beside) << beside.error;
    EXPECT_EQ(beside.value.faces.size(), cage.faces.size() + 6) << "no wall between them";
    EXPECT_NEAR(Box(Body(beside)).min.x, -Box(Body(beside)).max.x, 1e-6);
}

TEST(FreeformTest, LoopsCreasesAndHoles) {
    const auto cage = MakeBox(20, 20, 20, {2, 2, 2}).value;
    const auto edges = EdgesOf(cage);
    const auto upright = std::find_if(edges.begin(), edges.end(), [&](const auto& e) {
        const auto& a = cage.points[static_cast<std::size_t>(e[0])];
        const auto& b = cage.points[static_cast<std::size_t>(e[1])];
        return std::abs(a.z - b.z) > 1.0 && std::max(a.z, b.z) > 15.0;
    });
    ASSERT_NE(upright, edges.end());
    const auto looped = Edit(cage, Act(CageAction::InsertLoop, {}, {*upright}));
    ASSERT_TRUE(looped) << looped.error;
    EXPECT_EQ(looped.value.faces.size(), cage.faces.size() + 8) << "all the way around";
    EXPECT_EQ(looped.value.points.size(), cage.points.size() + 8);
    EXPECT_TRUE(IsClosed(looped.value));
    Body(looped);

    // Sharp edges all around the box bring the box back.
    const auto cube = MakeBox(20, 20, 20, {1, 1, 1}).value;
    const auto sharp = Edit(cube, Act(CageAction::Crease, {}, EdgesOf(cube)));
    ASSERT_TRUE(sharp) << sharp.error;
    const auto box = Box(Body(sharp));
    EXPECT_NEAR(Volume(Body(sharp)), box.SizeX() * box.SizeY() * box.SizeZ(), 1e-3);
    const auto smooth = Edit(sharp.value, Act(CageAction::Smooth, {}, EdgesOf(cube)));
    ASSERT_TRUE(smooth) << smooth.error;
    EXPECT_EQ(smooth.value, cube);
    EXPECT_FALSE(Edit(cube, Act(CageAction::Smooth, {}, EdgesOf(cube))));

    const auto open = Edit(cage, Act(CageAction::Delete, {FaceTowards(cage, {0.1, 0.1, 1})}));
    ASSERT_TRUE(open) << open.error;
    EXPECT_FALSE(IsClosed(open.value));
    EXPECT_EQ(KernelAdapter::Validate(Body(open).shape).solidCount, 0);
    std::vector<int> all(cage.faces.size());
    for (std::size_t f = 0; f < all.size(); ++f) {
        all[f] = static_cast<int>(f);
    }
    EXPECT_FALSE(Edit(cage, Act(CageAction::Delete, all)));
}

TEST(FreeformTest, RefiningKeepsTheShape) {
    const auto cage = MakeBox(40, 30, 20, {2, 2, 2});
    const auto finer = Edit(cage.value, Act(CageAction::Refine, {}));
    ASSERT_TRUE(finer) << finer.error;
    EXPECT_EQ(finer.value.faces.size(), 4 * cage.value.faces.size());
    EXPECT_NEAR(Volume(Body(finer)) / Volume(Body(cage)), 1.0, 1e-3);
}

TEST(FreeformTest, DamagedCagesAreRefused) {
    auto cage = MakeBox(20, 20, 20, {1, 1, 1}).value;
    EXPECT_EQ(CheckCage(cage), "");
    auto wrong = cage;
    std::reverse(wrong.faces[0].begin(), wrong.faces[0].end());
    EXPECT_NE(CheckCage(wrong), "");
    wrong = cage;
    wrong.faces[0][0] = 99;
    EXPECT_NE(CheckCage(wrong), "");
    wrong = cage;
    wrong.points.push_back({1, 2, 3});
    EXPECT_NE(CheckCage(wrong), "");
    wrong = cage;
    wrong.creases = {{0, 7}};
    EXPECT_NE(CheckCage(wrong), "");
    for (auto& face : cage.faces) {
        std::reverse(face.begin(), face.end());
    }
    EXPECT_FALSE(ShapeOf(cage)) << "it is inside out";
}

TEST(FreeformTest, AFormInADocumentIsSavedAndEdited) {
    document::DocumentSession session;
    document::FeatureNode form;
    form.type = document::FeatureType::Freeform;
    auto start = MakeBox(40, 30, 20, {2, 2, 2}).value;
    start.creases = {EdgesOf(start).front()};
    form.cage = std::make_shared<const Cage>(start);
    const auto added = session.AddFeature(form);
    ASSERT_TRUE(added.ok) << added.error;
    form = session.ListFeatures().front();
    const double before = session.GetBodyVolume("body_1").value;

    document::FeatureNode hole;
    hole.type = document::FeatureType::MoveBody;
    hole.targetBodyId = "body_1";
    hole.parameters = {{"dx", 100}};
    ASSERT_TRUE(session.AddFeature(hole).ok);

    // While a form is edited, its body is there without what comes after it, and has a preview.
    ASSERT_TRUE(session.BeginFeatureEdit(form.id).ok);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_LT(session.GetBodyBoundingBox("body_1").value.max.x, 50.0);
    auto changed = form;
    changed.cage = std::make_shared<const Cage>(
        Edit(start, {CageAction::Move, {{FaceTowards(start, {0.1, 0.1, 1})}, {}}, {0, 0, 10}, 0.0, {}, 1.0, 0.5, {}}).value);
    const auto preview = session.PreviewFeature(changed);
    ASSERT_TRUE(preview) << preview.error;
    ASSERT_EQ(preview.value.bodies.size(), 1u);
    EXPECT_EQ(preview.value.bodies.front().id, "body_1");
    EXPECT_TRUE(preview.value.removedBodyIds.empty());
    session.EndFeatureEdit();
    EXPECT_GT(session.GetBodyBoundingBox("body_1").value.min.x, 50.0);
    ASSERT_TRUE(session.UpdateFeature(changed).ok);
    EXPECT_GT(session.GetBodyVolume("body_1").value, before);

    const auto read = document::ParseCage(document::SerializeCage(*changed.cage));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value, *changed.cage) << "every point is exact";
    EXPECT_FALSE(document::ParseCage("{\"points\": 3}"));
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, before, 1e-6);
}

TEST(FreeformTest, SixFacesAroundAPointAreSmooth) {
    // Two faces of a box, extruded side by side, make corners with many faces.
    auto cage = MakeBox(40, 40, 20, {2, 2, 1});
    ASSERT_TRUE(cage);
    for (const Vec3 towards : {Vec3{0.6, 0.6, 1}, Vec3{-0.6, -0.6, 1}}) {
        cage = Edit(cage.value, {CageAction::Extrude, {{FaceTowards(cage.value, towards)}, {}}, {}, 15.0, {}, 1.0, 0.5, {}});
        ASSERT_TRUE(cage) << cage.error;
    }
    std::vector<int> faces(cage.value.points.size());
    for (const auto& f : cage.value.faces) {
        for (const int p : f) {
            ++faces[static_cast<std::size_t>(p)];
        }
    }
    EXPECT_GE(*std::max_element(faces.begin(), faces.end()), 6);
    EXPECT_LT(LargestKink(cage.value), 0.1);
    EXPECT_TRUE(KernelAdapter::Validate(Body(cage).shape).isValid);
}

TEST(FreeformTest, LinesInsideOfAFaceBelongToIt) {
    const auto cage = MakeBox(40, 30, 20, {2, 2, 2});
    const auto body = Body(cage);
    const auto inside = std::count(body.edges.begin(), body.edges.end(), -1);
    EXPECT_EQ(inside, 4 * static_cast<std::ptrdiff_t>(cage.value.faces.size())) << "four lines meet in the middle of each face";
    ASSERT_EQ(body.edgeFaces.size(), body.edges.size());
    for (const int face : body.edgeFaces) {
        EXPECT_GE(face, 0);
        EXPECT_LT(face, static_cast<int>(cage.value.faces.size()));
    }
}

TEST(FreeformTest, AFormCanBeDrilledAndRounded) {
    document::DocumentSession session;
    document::FeatureNode form;
    form.type = document::FeatureType::Freeform;
    form.cage = std::make_shared<const Cage>(MakeCylinder(20, 30, true, {8, 2, 1}).value);
    ASSERT_TRUE(session.AddFeature(form).ok);
    const double whole = session.GetBodyVolume("body_1").value;
    // The flat end consists of several faces.
    std::vector<std::string> top;
    for (const auto& face : session.ListFaces("body_1")) {
        if (face.info.centroid.z > 29.9) {
            top.push_back(face.id);
        }
    }
    ASSERT_FALSE(top.empty());

    document::FeatureNode shell;
    shell.type = document::FeatureType::Shell;
    shell.targetBodyId = "body_1";
    shell.targetFaceIds = top;
    shell.parameters = {{"thickness", -2}};
    const auto sharp = session.AddFeature(shell);
    EXPECT_FALSE(sharp.ok) << "it has a sharp edge at the other end, and must not stay solid without a word";

    document::FeatureNode fillet;
    fillet.type = document::FeatureType::Fillet;
    fillet.targetBodyId = "body_1";
    for (const auto& edge : session.ListEdges("body_1")) {
        const auto& e = edge.info;
        if (std::min(e.start.z, e.end.z) > 29.9 && std::hypot(e.start.x, e.start.y) > 15 && std::hypot(e.end.x, e.end.y) > 15) {
            fillet.targetEdgeIds.push_back(edge.id);
        }
    }
    ASSERT_FALSE(fillet.targetEdgeIds.empty());
    fillet.parameters = {{"radius", 2}};
    const auto rounded = session.AddFeature(fillet);
    EXPECT_TRUE(rounded.ok) << rounded.error;
    EXPECT_LT(session.GetBodyVolume("body_1").value, whole);
    EXPECT_TRUE(session.ValidateAll());
    ASSERT_TRUE(session.Undo().ok);

    document::FeatureNode hole;
    hole.type = document::FeatureType::Hole;
    hole.targetBodyId = "body_1";
    hole.targetFaceId = top.front();
    hole.parameters = {{"diameter", 4}, {"depth", 10}};
    const auto drilled = session.AddFeature(hole);
    EXPECT_TRUE(drilled.ok) << drilled.error;
    EXPECT_LT(session.GetBodyVolume("body_1").value, whole - 60.0);
    EXPECT_TRUE(session.ValidateAll());
}

TEST(FreeformTest, ASmoothFormCanBeHollowedOut) {
    const auto body = Body(MakeBox(60, 40, 30, {3, 2, 2}));
    std::vector<int> top;
    for (const auto& face : KernelAdapter::EnumerateFaces(body.shape)) {
        if (face.centroid.z > 28.0) {
            top.push_back(face.index);
        }
    }
    ASSERT_FALSE(top.empty());
    const auto hollow = KernelAdapter::MakeShell(body.shape, top, -2.0);
    ASSERT_TRUE(hollow) << hollow.error;
    EXPECT_TRUE(KernelAdapter::Validate(hollow.value).isValid);
    // Two millimeters of wall on the area that is left.
    double area = 0.0;
    for (const auto& face : KernelAdapter::EnumerateFaces(body.shape)) {
        area += std::find(top.begin(), top.end(), face.index) == top.end() ? face.area : 0.0;
    }
    EXPECT_GT(Volume({hollow.value, {}, {}, {}}), 1.7 * area);
    EXPECT_LT(Volume({hollow.value, {}, {}, {}}), 2.0 * area);
}
