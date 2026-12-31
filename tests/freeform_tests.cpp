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
        Edit(start, {CageAction::Move, {{FaceTowards(start, {0.1, 0.1, 1})}, {}}, {0, 0, 10}, 0.0, {}}).value);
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
        cage = Edit(cage.value, {CageAction::Extrude, {{FaceTowards(cage.value, towards)}, {}}, {}, 15.0, {}});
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
    // The other end has a sharp edge, so this only works once the pieces of the ends are merged.
    const auto cup = session.AddFeature(shell);
    ASSERT_TRUE(cup.ok) << cup.error;
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, whole - 28.0 * std::numbers::pi * 18.0 * 18.0, 0.01 * whole);
    EXPECT_TRUE(session.ValidateAll());
    ASSERT_TRUE(session.Undo().ok);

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

namespace {

/// An open edge at the end of a form that lies farthest in a direction.
CageEdge OpenEdge(const Cage& cage, const Vec3& to) {
    CageEdge best{};
    double most = -1e99;
    for (const auto& edge : EdgesOf(cage)) {
        std::size_t count = 0;
        for (const auto& face : cage.faces) {
            for (std::size_t i = 0; i < face.size(); ++i) {
                count += EdgeOf(face[i], face[(i + 1) % face.size()]) == edge ? 1u : 0u;
            }
        }
        const auto& a = cage.points[static_cast<std::size_t>(edge[0])];
        const auto& b = cage.points[static_cast<std::size_t>(edge[1])];
        const double sum = (a.x + b.x) * to.x + (a.y + b.y) * to.y + (a.z + b.z) * to.z;
        if (count == 1 && sum > most + 1e-9) {
            most = sum;
            best = edge;
        }
    }
    return best;
}

/// Two cages as one form that has two parts.
Cage Both(Cage a, const Cage& b, const Vec3& shift) {
    const int first = static_cast<int>(a.points.size());
    for (const auto& p : b.points) {
        a.points.push_back({p.x + shift.x, p.y + shift.y, p.z + shift.z});
    }
    for (auto face : b.faces) {
        for (int& p : face) {
            p += first;
        }
        a.faces.push_back(std::move(face));
    }
    return a;
}

} // namespace

TEST(FreeformTest, ABridgeMakesAHandle) {
    const auto cage = MakeBox(50, 20, 20, {5, 1, 1}).value;
    auto edit = Act(CageAction::Bridge, {FaceTowards(cage, {-0.01, 0, 1}), FaceTowards(cage, {0.01, 0, 1})});
    edit.arch = 2.0;
    const auto handle = Edit(cage, edit);
    ASSERT_TRUE(handle) << handle.error;
    EXPECT_EQ(handle.value.faces.size(), cage.faces.size() - 2 + 3 * 4);
    EXPECT_TRUE(IsClosed(handle.value));
    // A form with one hole through it: points - edges + faces is 0.
    EXPECT_EQ(static_cast<int>(handle.value.points.size() + handle.value.faces.size()) - static_cast<int>(EdgesOf(handle.value).size()), 0);
    const auto body = Body(handle);
    EXPECT_TRUE(KernelAdapter::Validate(body.shape).isValid);
    EXPECT_GT(Box(body).max.z, 30.0) << "it goes up and comes down again";
    EXPECT_NEAR(Box(body).max.x, -Box(body).min.x, 1e-6) << "it is not twisted";
    EXPECT_GT(Volume(body), Volume(Body(kernel::Result<Cage>::Success(cage))));

    // The mirror finds the other end of the handle.
    auto half = Act(CageAction::Bridge, {edit.selection.faces.front()});
    half.arch = 2.0;
    EXPECT_FALSE(Edit(cage, half)) << "one side only";
    half.mirror = kernel::Plane3{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    EXPECT_NEAR(Volume(Body(Edit(cage, half))), Volume(body), 1e-6);

    edit.segments = 0;
    EXPECT_FALSE(Edit(cage, edit));
    edit.segments = 3;
    edit.arch = std::nan("");
    EXPECT_FALSE(Edit(cage, edit));
}

TEST(FreeformTest, ABridgeCutsAHoleThroughABox) {
    const auto cage = MakeBox(30, 30, 10, {3, 3, 1}).value;
    const double before = Volume(Body(kernel::Result<Cage>::Success(cage)));
    auto edit = Act(CageAction::Bridge, {FaceTowards(cage, {0, 0, 1}), FaceTowards(cage, {0, 0, -1})});
    for (auto& f : edit.selection.faces) { // The middle ones of the top and the bottom
        const double side = f == edit.selection.faces.front() ? 1.0 : -1.0;
        for (std::size_t i = 0; i < cage.faces.size(); ++i) {
            double x = 0;
            double y = 0;
            double z = 0;
            for (const int p : cage.faces[i]) {
                x += cage.points[static_cast<std::size_t>(p)].x;
                y += cage.points[static_cast<std::size_t>(p)].y;
                z += cage.points[static_cast<std::size_t>(p)].z - 5.0;
            }
            if (std::abs(x) < 1e-6 && std::abs(y) < 1e-6 && z * side > 1.0) {
                f = static_cast<int>(i);
                break;
            }
        }
    }
    edit.segments = 1;
    const auto hole = Edit(cage, edit);
    ASSERT_TRUE(hole) << hole.error;
    const auto body = Body(hole);
    EXPECT_TRUE(KernelAdapter::Validate(body.shape).isValid);
    EXPECT_LT(Volume(body), before - 300.0);
    EXPECT_GT(Volume(body), 0.5 * before);
}

TEST(FreeformTest, HolesAreFilled) {
    // A tube with 8 edges at each end, and one with 5.
    for (const int around : {8, 5}) {
        const auto closed = MakeCylinder(10, 30, false, {around, 3, 1}).value;
        std::vector<int> ends;
        for (std::size_t f = 0; f < closed.faces.size(); ++f) {
            const auto& face = closed.faces[f];
            const double z = closed.points[static_cast<std::size_t>(face.front())].z;
            if (std::all_of(face.begin(), face.end(), [&](int p) { return std::abs(closed.points[static_cast<std::size_t>(p)].z - z) < 1e-9; })) {
                ends.push_back(static_cast<int>(f));
            }
        }
        const auto tube = Edit(closed, Act(CageAction::Delete, ends));
        ASSERT_TRUE(tube) << tube.error;
        ASSERT_FALSE(IsClosed(tube.value));
        auto edit = Act(CageAction::Fill, {}, {OpenEdge(tube.value, {0, 0, 1}), OpenEdge(tube.value, {0, 0, -1})});
        const auto filled = Edit(tube.value, edit);
        ASSERT_TRUE(filled) << filled.error;
        EXPECT_TRUE(IsClosed(filled.value)) << around;
        const auto body = Body(filled);
        EXPECT_TRUE(KernelAdapter::Validate(body.shape).isValid);
        EXPECT_EQ(KernelAdapter::Validate(body.shape).solidCount, 1);
        EXPECT_NEAR(Volume(body), Volume(Body(kernel::Result<Cage>::Success(closed))), 0.12 * Volume(body));
        EXPECT_FALSE(Edit(filled.value, Act(CageAction::Fill, {}, {EdgesOf(filled.value).front()}))) << "no hole is left there";
    }
}

TEST(FreeformTest, OpenEdgesAreWelded) {
    // Two sheets, one beside the other with a gap of 4.
    const auto sheet = MakePlane(20, 20, {2, 2, 1}).value;
    const auto two = Both(sheet, sheet, {24, 0, 0});
    std::vector<CageEdge> facing;
    for (const auto& edge : EdgesOf(two)) {
        const auto& a = two.points[static_cast<std::size_t>(edge[0])];
        const auto& b = two.points[static_cast<std::size_t>(edge[1])];
        if (std::abs(a.x - 12.0) < 2.1 && std::abs(b.x - 12.0) < 2.1) {
            facing.push_back(edge);
        }
    }
    ASSERT_EQ(facing.size(), 4u);
    auto edit = Act(CageAction::Weld, {}, facing);
    edit.wholeOpenings = false;
    const auto welded = Edit(two, edit);
    ASSERT_TRUE(welded) << welded.error;
    EXPECT_EQ(welded.value.points.size(), two.points.size() - 3);
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(Body(welded).shape).value, 44.0 * 20.0, 1e-6);

    edit.action = CageAction::Bridge;
    edit.segments = 2;
    const auto bridged = Edit(two, edit);
    ASSERT_TRUE(bridged) << bridged.error;
    EXPECT_EQ(bridged.value.faces.size(), two.faces.size() + 4);
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(Body(bridged).shape).value, 44.0 * 20.0, 1e-6);
    edit.selection.edges.pop_back();
    EXPECT_FALSE(Edit(two, edit)) << "one edge against two";

    // All the way around, two sheets make a closed cushion. Seen from outside, one must face down.
    auto below = sheet;
    for (auto& face : below.faces) {
        std::reverse(face.begin(), face.end());
    }
    const auto apart = Both(sheet, below, {0, 0, -10});
    auto around = Act(CageAction::Bridge, {}, {OpenEdge(apart, {0, 0.1, 1}), OpenEdge(apart, {0, 0.1, -1})});
    const auto cushion = Edit(apart, around);
    ASSERT_TRUE(cushion) << cushion.error;
    EXPECT_TRUE(IsClosed(cushion.value));
    const auto body = Body(cushion);
    EXPECT_TRUE(KernelAdapter::Validate(body.shape).isValid);
    EXPECT_GT(Volume(body), 1000.0);
}

TEST(FreeformTest, EdgesAndFacesBecomeOnePoint) {
    const auto cage = MakeBox(20, 20, 20, {2, 2, 2}).value;
    const int top = FaceTowards(cage, {0.1, 0.1, 1});
    const auto point = Edit(cage, Act(CageAction::Collapse, {top}));
    ASSERT_TRUE(point) << point.error;
    EXPECT_EQ(point.value.faces.size(), cage.faces.size() - 1);
    EXPECT_EQ(point.value.points.size(), cage.points.size() - 3);
    EXPECT_TRUE(IsClosed(point.value));
    EXPECT_TRUE(KernelAdapter::Validate(Body(point).shape).isValid);
    const auto& face = cage.faces[static_cast<std::size_t>(top)];
    const auto edge = Edit(cage, Act(CageAction::Collapse, {}, {EdgeOf(face[0], face[1])}));
    ASSERT_TRUE(edge) << edge.error;
    EXPECT_EQ(edge.value.points.size(), cage.points.size() - 1);
    Body(edge);
    std::vector<int> all(cage.faces.size());
    for (std::size_t f = 0; f < all.size(); ++f) {
        all[f] = static_cast<int>(f);
    }
    EXPECT_FALSE(Edit(cage, Act(CageAction::Collapse, all)));
}
