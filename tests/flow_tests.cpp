#include "spark3d/generators/rocket_shapes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/rocket_design.hpp"
#include "spark3d/simulation/flow_case.hpp"
#include "spark3d/simulation/flow_results.hpp"
#include "spark3d/simulation/flow_space.hpp"
#include "spark3d/simulation/report.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::simulation;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;

constexpr double kPi = std::numbers::pi;

/// A pipe along Z with the ends at 0 and `length`.
Shape Pipe(double inner, double outer, double length) {
    const auto rod = KernelAdapter::MakeCylinder(0.5 * outer, length);
    const auto hole = KernelAdapter::MakeCylinder(0.5 * inner, length);
    return KernelAdapter::Boolean(rod.value, hole.value, BooleanOp::Cut).value;
}

/// The flat face that looks along `normal`, the farthest one that way.
int FaceTowards(const Shape& shape, const Vec3& normal) {
    int found = -1;
    double farthest = -1.0e30;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        const double along = face.normal.x * normal.x + face.normal.y * normal.y + face.normal.z * normal.z;
        const double at = face.centroid.x * normal.x + face.centroid.y * normal.y + face.centroid.z * normal.z;
        if (face.surfaceType == kernel::FaceSurfaceType::Plane && along > 0.99 && at > farthest) {
            farthest = at;
            found = face.index;
        }
    }
    return found;
}

Load Opening(int id, LoadKind kind, double magnitude) {
    Load load;
    load.id = id;
    load.name = "Opening " + std::to_string(id);
    load.kind = kind;
    load.faceIds = {"face" + std::to_string(id)};
    load.magnitude = magnitude;
    return load;
}

RunRequest PipeRequest(const Shape& pipe, Load in, Load out, const Fluid& fluid) {
    RunRequest request;
    request.shape = pipe;
    request.study.kind = StudyKind::Flow;
    request.study.bodyId = "body_1";
    request.study.fluid = fluid;
    request.study.loads = {std::move(in), std::move(out)};
    request.faceIndices = {{"face1", FaceTowards(pipe, {0, 0, -1})}, {"face2", FaceTowards(pipe, {0, 0, 1})}};
    return request;
}

/// A model rocket of 330 mm with a diameter of 25 mm and three fins, in meters. A tip chord of 0
/// makes fins that end in a point, and `smooth` gives them a curved outline.
rocketry::RocketDesign RocketDesign(double finThickness, double tipChord, rocketry::NoseShape nose, bool smooth = false) {
    rocketry::RocketDesign design;
    design.body.push_back({"Nose", 0.1, 0.0, 0.0125, 1.0, 100.0, nose, 1.0});
    design.body.push_back({"Tube", 0.23, 0.0125, 0.0125, 1.0, 100.0});
    rocketry::FinSet fins;
    fins.count = 3;
    fins.position = 0.28;
    fins.thickness = finThickness;
    fins.density = 160.0;
    fins.outline = smooth ? rocketry::EllipticalFin(0.05, 0.035) : rocketry::TrapezoidalFin(0.05, tipChord, 0.025, 0.035);
    fins.isSmooth = smooth;
    design.fins.push_back(fins);
    return design;
}

/// Its outer shape as one solid in mm, with the nose at the origin and the tail towards -Z.
Shape RocketShape(const rocketry::RocketDesign& design) {
    std::vector<Shape> parts;
    double from = 0.0;
    for (const auto& section : design.body) {
        const auto part = generators::MakeRocketSection(section);
        EXPECT_TRUE(part) << part.error;
        parts.push_back(kernel::TranslateShape(part.value, {0.0, 0.0, -1000.0 * from}).value);
        from += section.length;
    }
    for (const auto& fins : design.fins) {
        for (int i = 0; i < fins.count; ++i) {
            const auto fin = generators::MakeRocketFin(fins, design.body.back().aftRadius, 360.0 * i / fins.count);
            EXPECT_TRUE(fin) << fin.error;
            parts.push_back(kernel::TranslateShape(fin.value, {0.0, 0.0, -1000.0 * fins.position}).value);
        }
    }
    const auto whole = kernel::UniteSolids(parts);
    EXPECT_TRUE(whole) << whole.error;
    return whole.value;
}

double Volume(const FlowMesh& mesh) {
    double sum = 0.0;
    for (const auto& t : mesh.tetrahedra) {
        const auto p = [&](std::size_t k) { return mesh.nodes[static_cast<std::size_t>(t[k])]; };
        const Vec3 u{p(1).x - p(0).x, p(1).y - p(0).y, p(1).z - p(0).z};
        const Vec3 v{p(2).x - p(0).x, p(2).y - p(0).y, p(2).z - p(0).z};
        const Vec3 w{p(3).x - p(0).x, p(3).y - p(0).y, p(3).z - p(0).z};
        sum += std::abs(w.x * (u.y * v.z - u.z * v.y) + w.y * (u.z * v.x - u.x * v.z) + w.z * (u.x * v.y - u.y * v.x)) / 6.0;
    }
    return sum;
}

std::size_t Count(const FlowSpace& space, FlowBoundary kind) {
    return static_cast<std::size_t>(
        std::count_if(space.faces.begin(), space.faces.end(), [kind](const auto& f) { return f.kind == kind; }));
}

TEST(FlowSpaceTest, SpaceAroundABodyHasTheBodyCutOut) {
    const auto box = KernelAdapter::MakeBox(40.0, 20.0, 10.0);
    const auto space = SpaceAround(box.value, {1.0, 1.0, 0.0}); // Slanted wind turns the space with it.
    ASSERT_TRUE(space) << space.error;
    EXPECT_TRUE(space.value.around);
    EXPECT_NEAR(space.value.length, 60.0 / std::sqrt(2.0), 1.0e-3);
    EXPECT_NEAR(space.value.width, 60.0 / std::sqrt(2.0), 1.0e-3);
    EXPECT_EQ(Count(space.value, FlowBoundary::Wall), 6U);
    EXPECT_EQ(Count(space.value, FlowBoundary::Upwind), 1U);
    EXPECT_EQ(Count(space.value, FlowBoundary::Downwind), 1U);
    EXPECT_EQ(Count(space.value, FlowBoundary::Side), 4U);
    const auto faces = KernelAdapter::EnumerateFaces(space.value.shape);
    ASSERT_EQ(faces.size(), space.value.faces.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (space.value.faces[i].kind == FlowBoundary::Upwind) { // Looks against the wind
            EXPECT_NEAR(faces[i].normal.x, -std::sqrt(0.5), 1.0e-6);
            EXPECT_NEAR(faces[i].normal.y, -std::sqrt(0.5), 1.0e-6);
        }
    }
}

TEST(FlowSpaceTest, SpaceInsideAPipeIsClosedAtItsEnds) {
    const auto pipe = Pipe(10.0, 14.0, 50.0);
    const auto space = SpaceInside(pipe, {{1, {FaceTowards(pipe, {0, 0, -1})}}, {2, {FaceTowards(pipe, {0, 0, 1})}}});
    ASSERT_TRUE(space) << space.error;
    EXPECT_NEAR(std::abs(KernelAdapter::ComputeVolume(space.value.shape).value), kPi * 25.0 * 50.0, 1.0);
    EXPECT_EQ(Count(space.value, FlowBoundary::Opening), 2U);
    EXPECT_EQ(Count(space.value, FlowBoundary::Wall), 1U);
}

TEST(FlowSpaceTest, BoltHolesBesideTheOpeningAreLeftOut) {
    auto shape = Pipe(10.0, 40.0, 50.0);
    // One hole all the way through, and a blind one.
    for (const auto& [x, depth] : {std::pair{13.0, 60.0}, std::pair{-13.0, 10.0}}) {
        const auto drill = KernelAdapter::MakeCylinder(2.0, depth, {{x, 0.0, depth > 50.0 ? -5.0 : 0.0}, {0, 0, 1}});
        ASSERT_TRUE(drill) << drill.error;
        shape = KernelAdapter::Boolean(shape, drill.value, BooleanOp::Cut).value;
    }
    const FlowOpening in{1, {FaceTowards(shape, {0, 0, -1})}};
    const FlowOpening out{2, {FaceTowards(shape, {0, 0, 1})}};
    const auto space = SpaceInside(shape, {in, out});
    ASSERT_TRUE(space) << space.error;
    EXPECT_NEAR(std::abs(KernelAdapter::ComputeVolume(space.value.shape).value), kPi * 25.0 * 50.0, 1.0);

    const auto second = KernelAdapter::MakeCylinder(4.0, 60.0, {{0.0, 13.0, -5.0}, {0, 0, 1}});
    const auto two = KernelAdapter::Boolean(shape, second.value, BooleanOp::Cut).value;
    const auto unclear = SpaceInside(two, {{1, {FaceTowards(two, {0, 0, -1})}}, {2, {FaceTowards(two, {0, 0, 1})}}});
    EXPECT_NE(unclear.error.find("separate spaces"), std::string::npos) << unclear.error;
}

TEST(FlowSpaceTest, SaysWhyThereIsNoSpaceInside) {
    const auto pipe = Pipe(10.0, 14.0, 50.0);
    const int in = FaceTowards(pipe, {0, 0, -1});
    const auto open = SpaceInside(pipe, {{1, {in}}});
    EXPECT_FALSE(open);
    EXPECT_NE(open.error.find("not closed"), std::string::npos) << open.error;
    const auto faces = KernelAdapter::EnumerateFaces(pipe);
    const auto round = std::find_if(faces.begin(), faces.end(), [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    ASSERT_NE(round, faces.end());
    const auto curved = SpaceInside(pipe, {{1, {round->index}}});
    EXPECT_NE(curved.error.find("flat face"), std::string::npos) << curved.error;
    EXPECT_FALSE(SpaceInside(pipe, {{1, {99}}}));
    EXPECT_FALSE(SpaceInside(pipe, {}));
    EXPECT_FALSE(SpaceAround(pipe, {0, 0, 0}));
}

TEST(FlowMeshTest, PrismsFillTheSameSpace) {
    const auto pipe = Pipe(10.0, 14.0, 30.0);
    const auto space = SpaceInside(pipe, {{1, {FaceTowards(pipe, {0, 0, -1})}}, {2, {FaceTowards(pipe, {0, 0, 1})}}});
    ASSERT_TRUE(space) << space.error;
    meshing::VolumeMeshOptions options;
    options.size = 2.0;
    const auto solid = meshing::GmshMesher::MeshSolid(space.value.shape, options);
    ASSERT_TRUE(solid) << solid.error;
    const auto plain = BuildFlowMesh(solid.value, space.value, {0, 1.4, 0.5});
    const auto layered = BuildFlowMesh(solid.value, space.value);
    ASSERT_TRUE(plain) << plain.error;
    ASSERT_TRUE(layered) << layered.error;
    EXPECT_EQ(plain.value.cellCount, solid.value.elements.size());
    std::size_t walls = 0;
    for (const auto& patch : layered.value.patches) {
        walls += patch.kind == FlowBoundary::Wall ? patch.triangles.size() : 0U;
        EXPECT_GT(patch.faceCount, 0U) << patch.name;
    }
    EXPECT_EQ(layered.value.cellCount, plain.value.cellCount + 5 * walls);
    EXPECT_NEAR(Volume(layered.value), Volume(plain.value), 1.0e-3 * Volume(plain.value));

    // As OpenFOAM needs them: from the lower to the higher cell, sorted, and closed around each cell.
    for (const auto& mesh : {plain.value, layered.value}) {
        std::vector<Vec3> sums(mesh.cellCount);
        std::pair<int, int> last{-1, -1};
        for (const auto& face : mesh.faces) {
            if (face.neighbour >= 0) {
                EXPECT_LT(face.owner, face.neighbour);
                EXPECT_LT(last, std::pair(face.owner, face.neighbour));
                last = {face.owner, face.neighbour};
            }
            Vec3 area;
            const auto p = [&](std::size_t k) { return mesh.nodes[static_cast<std::size_t>(face.nodes[k])]; };
            const std::size_t corners = face.nodes[3] < 0 ? 3 : 4;
            for (std::size_t k = 0; k < corners; ++k) {
                const Vec3 a = p(k);
                const Vec3 b = p((k + 1) % corners);
                area = {area.x + 0.5 * (a.y * b.z - a.z * b.y), area.y + 0.5 * (a.z * b.x - a.x * b.z), area.z + 0.5 * (a.x * b.y - a.y * b.x)};
            }
            for (const auto& [cell, sign] : {std::pair{face.owner, 1.0}, std::pair{face.neighbour, -1.0}}) {
                if (cell >= 0) {
                    auto& s = sums[static_cast<std::size_t>(cell)];
                    s = {s.x + sign * area.x, s.y + sign * area.y, s.z + sign * area.z};
                }
            }
        }
        for (const auto& s : sums) {
            ASSERT_LT(std::hypot(s.x, s.y, s.z), 1.0e-9);
        }
    }

    // A slice across the pipe has the area of the opening.
    const std::vector<double> ones(layered.value.nodes.size(), 1.0);
    const auto slice = SliceFlow(layered.value, ones, {{0, 0, 13.0}, {0, 0, 1}, {1, 0, 0}});
    double area = 0.0;
    for (const auto& t : slice.triangles) {
        const auto& a = slice.points[static_cast<std::size_t>(t[0])];
        const auto& b = slice.points[static_cast<std::size_t>(t[1])];
        const auto& c = slice.points[static_cast<std::size_t>(t[2])];
        EXPECT_NEAR(a.z, 13.0, 1.0e-9);
        area += 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
    }
    EXPECT_NEAR(area, kPi * 25.0, 0.05 * kPi * 25.0);
}

TEST(FlowSpaceTest, ATipIsSharedByThreeFaces) {
    // Triangles around the tip of one face that goes all the way round fold over each other.
    const auto cone = KernelAdapter::MakeCone(10.0, 0.0, 60.0);
    ASSERT_TRUE(cone) << cone.error;
    const auto space = SpaceAround(cone.value, {0.0, 0.0, -1.0});
    ASSERT_TRUE(space) << space.error;
    EXPECT_EQ(Count(space.value, FlowBoundary::Wall), 4U); // Three around the tip and the flat end
    EXPECT_EQ(space.value.faces.size(), KernelAdapter::EnumerateFaces(space.value.shape).size());
    // A cylinder has no tip and stays as it is.
    const auto rod = SpaceAround(KernelAdapter::MakeCylinder(10.0, 60.0).value, {0.0, 0.0, -1.0});
    ASSERT_TRUE(rod) << rod.error;
    EXPECT_EQ(Count(rod.value, FlowBoundary::Wall), 3U);
    for (const double size : {2.0, 6.0}) { // Smaller and much larger than the tip is wide
        const auto mesh = MeshFlow(space.value, SizesAround(space.value, {0.0, 0.0, -1.0}, size));
        EXPECT_TRUE(mesh) << size << ": " << mesh.error;
    }
}

TEST(FlowSizesTest, ElementsAreSmallAtThinEdgesAndBehindTheBody) {
    const Vec3 wind{0.0, 0.0, -1.0};
    const auto space = SpaceAround(RocketShape(RocketDesign(0.002, 0.03, rocketry::NoseShape::Ogive)), wind);
    ASSERT_TRUE(space) << space.error;
    const auto sizes = SizesAround(space.value, wind, 4.0);
    ASSERT_TRUE(sizes.sizeAt);
    const auto faces = KernelAdapter::EnumerateFaces(space.value.shape);
    ASSERT_EQ(sizes.faceSizes.size(), Count(space.value, FlowBoundary::Wall));
    std::size_t narrow = 0;
    for (const auto& local : sizes.faceSizes) {
        ASSERT_EQ(local.faceIndices.size(), 1U);
        const auto& face = faces[static_cast<std::size_t>(local.faceIndices.front())];
        EXPECT_EQ(space.value.faces[static_cast<std::size_t>(face.index)].kind, FlowBoundary::Wall);
        const bool isEdge = face.surfaceType == kernel::FaceSurfaceType::Plane && face.area < 100.0; // Of a fin, 2 mm wide
        narrow += isEdge ? 1U : 0U;
        if (isEdge) {
            EXPECT_LT(local.size, 2.0) << face.index; // More than one element across
            EXPECT_GT(local.size, 0.4) << face.index;
        } else {
            EXPECT_DOUBLE_EQ(local.size, 4.0) << face.index;
        }
    }
    EXPECT_EQ(narrow, 9U); // Front, outer and rear edge of three fins

    // In the middle of the tube, at the outer edge of a fin, and far away
    EXPECT_NEAR(sizes.sizeAt({12.5, 0.0, -200.0}), 4.0, 0.3);
    EXPECT_LT(sizes.sizeAt({47.5, 0.0, -320.0}), 1.6);
    EXPECT_NEAR(sizes.sizeAt({112.5, 0.0, -200.0}), 4.0 + 0.35 * 100.0, 2.0);
    // On the flat side of a fin the elements grow away from its edges.
    EXPECT_GT(sizes.sizeAt({30.0, 1.0, -312.0}), 2.0 * sizes.sizeAt({46.5, 1.0, -320.0}));
    // The end of the tube is where the flow leaves the body. The elements are smaller there, and
    // stay small in its wake: 50 mm behind they are far smaller than 50 mm beside the tube.
    EXPECT_LT(sizes.sizeAt({0.0, 5.0, -330.0}), 0.5 * 4.0);
    EXPECT_LT(sizes.sizeAt({0.0, 5.0, -380.0}), 0.5 * sizes.sizeAt({-62.5, 0.0, -200.0}));
    EXPECT_GT(sizes.sizeAt({0.0, 5.0, -380.0}), sizes.sizeAt({0.0, 5.0, -330.0}));
    // In front of the nose they grow as beside the body.
    EXPECT_NEAR(sizes.sizeAt({0.0, 0.0, 50.0}), sizes.sizeAt({-62.5, 0.0, -200.0}), 4.0);

    // A cube has no narrow face. Its rear face is a sixth of its walls, which is too much to
    // make much smaller.
    const auto around = SpaceAround(KernelAdapter::MakeBox(100.0, 100.0, 100.0).value, {0.0, -1.0, 0.0});
    ASSERT_TRUE(around) << around.error;
    const auto plain = SizesAround(around.value, {0.0, -1.0, 0.0}, 14.0);
    for (const auto& local : plain.faceSizes) {
        EXPECT_DOUBLE_EQ(local.size, 14.0);
    }
    EXPECT_NEAR(plain.sizeAt({50.0, 100.0, 50.0}), 14.0, 1.5); // In front
    EXPECT_GT(plain.sizeAt({50.0, 0.0, 50.0}), 0.6 * 14.0);    // Behind
    EXPECT_LT(plain.sizeAt({50.0, 0.0, 50.0}), 14.0);
}

TEST(FlowMeshTest, RocketsWithThinFinsAndSharpTipsCanBeMeshed) {
    struct Case {
        double thickness; // m
        double tipChord;  // m
        rocketry::NoseShape nose;
        bool smooth;
        double size; // mm. 0 lets SizesAround pick one
    };
    const Vec3 wind{0.0, 0.0, -1.0};
    for (const Case& c : {Case{0.002, 0.03, rocketry::NoseShape::Ogive, false, 0.0},
                          Case{0.0008, 0.0, rocketry::NoseShape::Conical, false, 0.0},
                          Case{0.005, 0.03, rocketry::NoseShape::Ellipsoid, true, 0.0},
                          Case{0.002, 0.03, rocketry::NoseShape::Ogive, false, 8.0}}) { // Elements far larger than the fins are thick
        const std::string name = std::to_string(c.thickness) + " " + std::to_string(c.tipChord) + " " + std::to_string(c.size);
        const auto space = SpaceAround(RocketShape(RocketDesign(c.thickness, c.tipChord, c.nose, c.smooth)), wind);
        ASSERT_TRUE(space) << name << ": " << space.error;
        const auto mesh = MeshFlow(space.value, SizesAround(space.value, wind, c.size));
        ASSERT_TRUE(mesh) << name << ": " << mesh.error;
        // Few enough cells to solve within minutes on one processor
        EXPECT_GT(mesh.value.cellCount, 20000U) << name;
        EXPECT_LT(mesh.value.cellCount, 250000U) << name;
        for (const auto& patch : mesh.value.patches) {
            EXPECT_GT(patch.faceCount, 0U) << name << ": " << patch.name;
        }
    }
}

TEST(FlowMeshTest, TriesAgainWithSmallerElements) {
    const auto pipe = Pipe(10.0, 14.0, 30.0);
    const auto space = SpaceInside(pipe, {{1, {FaceTowards(pipe, {0, 0, -1})}}, {2, {FaceTowards(pipe, {0, 0, 1})}}});
    ASSERT_TRUE(space) << space.error;
    meshing::VolumeMeshOptions options;
    options.size = 3.0;
    const auto once = MeshFlow(space.value, options);
    ASSERT_TRUE(once) << once.error;

    // Sizes that Gmsh cannot use at first, and that are fine once they are smaller.
    options.sizeAt = [](const Vec3&) -> double { return 3.0; };
    options.faceSizes.push_back({{0}, 3.0});
    int asked = 0;
    auto failing = options;
    failing.sizeAt = [&asked](const Vec3&) -> double {
        if (++asked < 3) {
            throw std::runtime_error("No size here");
        }
        return 3.0;
    };
    const auto again = MeshFlow(space.value, failing);
    ASSERT_TRUE(again) << again.error;
    EXPECT_GT(again.value.cellCount, once.value.cellCount);

    failing.sizeAt = [](const Vec3&) -> double { throw std::runtime_error("No size here"); };
    const auto never = MeshFlow(space.value, failing);
    EXPECT_FALSE(never);
    EXPECT_FALSE(never.error.empty());
}

TEST(FlowViewTest, CutsAndLinesEndAtTheBox) {
    // A square of 10 x 10 mm with the value x
    const ColoredSurface square{{{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}}, {{0, 1, 2}, {0, 2, 3}}, {0.0, 10.0, 10.0, 0.0}};
    kernel::BoundingBox box;
    box.min = {2, -5, -1};
    box.max = {6, 5, 1};
    const auto cut = ClipTo(square, box);
    ASSERT_EQ(cut.points.size(), cut.values.size());
    double area = 0.0;
    for (const auto& t : cut.triangles) {
        const auto& a = cut.points[static_cast<std::size_t>(t[0])];
        const auto& b = cut.points[static_cast<std::size_t>(t[1])];
        const auto& c = cut.points[static_cast<std::size_t>(t[2])];
        area += 0.5 * ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
    }
    EXPECT_NEAR(area, 20.0, 1.0e-9);
    for (std::size_t i = 0; i < cut.points.size(); ++i) {
        EXPECT_NEAR(cut.values[i], cut.points[i].x, 1.0e-9);
    }
    box.min.x = 20.0;
    box.max.x = 30.0;
    EXPECT_TRUE(ClipTo(square, box).triangles.empty());

    FlowLine line;
    for (const double x : {0.0, 3.0, 4.0, 8.0, 5.0, 4.0, 1.0}) {
        line.points.push_back({x, 0, 0});
        line.speeds.push_back(x);
        line.pressures.push_back(-x);
    }
    box.min.x = 2.0;
    box.max.x = 6.0;
    const auto parts = ClipTo(std::vector{line}, box);
    ASSERT_EQ(parts.size(), 2U);
    EXPECT_EQ(parts[0].speeds, (std::vector<double>{3.0, 4.0}));
    EXPECT_EQ(parts[1].pressures, (std::vector<double>{-5.0, -4.0}));
}

TEST(FlowCaseTest, FilesHoldNoCodeAndNoPaths) {
    const auto pipe = Pipe(10.0, 14.0, 30.0);
    const auto space = SpaceInside(pipe, {{1, {FaceTowards(pipe, {0, 0, -1})}}, {2, {FaceTowards(pipe, {0, 0, 1})}}});
    meshing::VolumeMeshOptions options;
    options.size = 4.0;
    const auto solid = meshing::GmshMesher::MeshSolid(space.value.shape, options);
    const auto mesh = BuildFlowMesh(solid.value, space.value);
    ASSERT_TRUE(mesh) << mesh.error;
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_flow_case_test";
    std::filesystem::remove_all(folder);
    FlowCase flow;
    flow.turbulent = true;
    flow.openings = {{1, false, 2.5, 0.0}, {2, true, 0.0, 1204.0}};
    flow.density = 1.204;
    ASSERT_TRUE(WriteFlowCase(folder, mesh.value, flow));
    std::map<std::string, std::string> texts;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file()) {
            std::ifstream in(entry.path());
            std::ostringstream text;
            text << in.rdbuf();
            texts[entry.path().filename().string()] = text.str();
            for (const char* word : {"#", "code", "systemCall", "libs"}) {
                EXPECT_EQ(text.str().find(word), std::string::npos) << entry.path() << ": " << word;
            }
        }
    }
    for (const char* name : {"U", "p", "k", "omega", "nut", "points", "faces", "owner", "neighbour", "boundary", "controlDict"}) {
        EXPECT_TRUE(texts.contains(name)) << name;
    }
    EXPECT_NE(texts["U"].find("refValue uniform -2.5"), std::string::npos);
    EXPECT_NE(texts["p"].find("p0 uniform 1000"), std::string::npos);
    std::filesystem::remove_all(folder);
}

class FlowSolveTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!FlowSolverIsInstalled()) {
            GTEST_SKIP() << "OpenFOAM is not installed";
        }
    }
};

TEST_F(FlowSolveTest, SlowFlowThroughAPipeHasTheKnownPressureDrop) {
    // 10 mm, 1 m/s, Reynolds number 50: the flow is even after 3 diameters.
    const auto pipe = Pipe(10.0, 14.0, 80.0);
    const Fluid syrup{"Syrup", 1000.0, 200.0};
    const double liters = 1.0 * kPi * 25.0e-6 * 60000.0;
    auto request = PipeRequest(pipe, Opening(1, LoadKind::FlowVolume, liters), Opening(2, LoadKind::FlowPressure, 0.0), syrup);
    int iterations = 0;
    request.onIteration = [&](int done, int) { iterations = done; };
    const auto run = RunStudy(request);
    ASSERT_TRUE(run) << run.error;
    ASSERT_TRUE(run.value.flow);
    const auto& flow = *run.value.flow;
    EXPECT_FALSE(flow.turbulent);
    EXPECT_TRUE(flow.settled);
    EXPECT_GT(iterations, 10);
    EXPECT_NEAR(flow.reynolds, 50.0, 2.0);
    ASSERT_EQ(flow.totals.openings.size(), 2U);
    for (const auto& opening : flow.totals.openings) {
        EXPECT_NEAR(opening.flow * 60000.0, opening.loadId == 1 ? liters : -liters, 0.01 * liters);
    }
    // Between two places where the flow no longer changes: 32 mu v L / d^2
    const auto pressureAt = [&](double z) {
        const auto slice = SliceFlow(flow.mesh, flow.pressure, {{0, 0, z}, {0, 0, 1}, {1, 0, 0}});
        double sum = 0.0;
        for (const double p : slice.values) {
            sum += p;
        }
        return sum / static_cast<double>(slice.values.size());
    };
    const double theory = 32.0 * 0.2 * 1.0 * 0.03 / (0.01 * 0.01);
    EXPECT_NEAR(pressureAt(40.0) - pressureAt(70.0), theory, 0.12 * theory);
    // The speed in the middle is twice the average.
    const auto speeds = ValuesOf(run.value, 0, Quantity::FlowSpeed);
    EXPECT_NEAR(RangeOf(speeds).high.value, 2.0, 0.15);

    const auto lines = FlowLines(flow, LineStarts(flow, 12));
    ASSERT_GE(lines.size(), 10U);
    for (const auto& line : lines) {
        EXPECT_EQ(line.points.size(), line.speeds.size());
        EXPECT_LT(line.points.front().z, 2.0);
        EXPECT_GT(line.points.back().z, 70.0);
    }
}

TEST_F(FlowSolveTest, WindPushesOnACubeAsMeasured) {
    const auto cube = KernelAdapter::MakeBox(100.0, 100.0, 100.0);
    RunRequest request;
    request.shape = cube.value;
    request.study.kind = StudyKind::Flow;
    request.study.bodyId = "body_1";
    Load wind;
    wind.id = 1;
    wind.kind = LoadKind::Wind;
    wind.magnitude = 20.0;
    wind.along = LoadDirection::Vector;
    wind.direction = {0.0, -2.0, 0.0};
    request.study.loads = {wind};
    request.study.elementSize = 14.0;
    const auto run = RunStudy(request);
    ASSERT_TRUE(run) << run.error;
    const auto& flow = *run.value.flow;
    EXPECT_TRUE(flow.turbulent);
    EXPECT_NEAR(flow.referenceArea, 10000.0, 100.0);
    const double push = -(flow.totals.pressureForce.y + flow.totals.frictionForce.y);
    const double coefficient = push / (0.5 * 1.204 * 20.0 * 20.0 * 0.01);
    RecordProperty("DragCoefficient", std::to_string(coefficient));
    EXPECT_NEAR(coefficient, 1.05, 0.13); // Measured for a cube that faces the wind
    EXPECT_LT(std::abs(flow.totals.pressureForce.x), 0.1 * push);
    const auto text = WriteReport(run.value, {});
    EXPECT_NE(text.find("Drag coefficient"), std::string::npos);
}

TEST_F(FlowSolveTest, DragOfARocketWithFinsIsNearItsEstimate) {
    // A short rocket, so that the test takes about a minute: 150 mm long, with three fins of 3 mm.
    auto design = RocketDesign(0.003, 0.015, rocketry::NoseShape::Ogive);
    design.body[0].length = 0.06;
    design.body[1].length = 0.09;
    design.fins[0].position = 0.12;
    design.fins[0].outline = rocketry::TrapezoidalFin(0.03, 0.015, 0.015, 0.02);
    RunRequest request;
    request.shape = RocketShape(design);
    request.study.kind = StudyKind::Flow;
    request.study.bodyId = "body_1";
    Load wind;
    wind.id = 1;
    wind.kind = LoadKind::Wind;
    wind.magnitude = 50.0;
    wind.along = LoadDirection::Vector;
    wind.direction = {0.0, 0.0, -1.0};
    request.study.loads = {wind};
    const auto run = RunStudy(request);
    ASSERT_TRUE(run) << run.error;
    const auto& flow = *run.value.flow;
    EXPECT_TRUE(flow.turbulent);
    EXPECT_TRUE(flow.settled);
    EXPECT_LT(flow.mesh.cellCount, 120000U);
    // The tube from the front, and the three fins beside it
    EXPECT_NEAR(flow.referenceArea, kPi * 12.5 * 12.5 + 3.0 * 3.0 * 20.0, 15.0);

    // As coefficients for the cross section of the tube, like the quick estimate of the rocket
    const rocketry::RocketAerodynamics estimate(design);
    const auto expected = estimate.Drag(50.0, rocketry::StandardAir(0.0));
    const double scale = 0.5 * request.study.fluid.densityKgM3 * 50.0 * 50.0 * estimate.ReferenceArea();
    const double friction = flow.totals.frictionForce.z / -scale;
    const double pressure = flow.totals.pressureForce.z / -scale;
    RecordProperty("Friction", std::to_string(friction));
    RecordProperty("Pressure", std::to_string(pressure));
    RecordProperty("Estimate", std::to_string(expected.Total()));
    // The estimate takes a painted surface, which rubs up to a third more than the smooth walls
    // here: 0.61 to 0.70 of it for rockets of 330 mm, and 0.64 for this one.
    EXPECT_GT(friction, 0.5 * expected.friction);
    EXPECT_LT(friction, 0.95 * expected.friction);
    // The low pressure behind the tube and behind the blunt edges of the fins comes out too low
    // with elements of the automatic size, and smaller ones bring the drag down. The estimate also
    // takes less for the rear edge of a fin than wide flat plates have. Together: 1.7 to 1.9 times
    // the estimate for the pressure, and 1.0 (no fins) to 1.4 times (this one) for all the drag.
    EXPECT_GT(pressure, 1.2 * (expected.pressure + expected.base));
    EXPECT_LT(pressure, 2.3 * (expected.pressure + expected.base));
    EXPECT_GT(friction + pressure, 1.0 * expected.Total());
    EXPECT_LT(friction + pressure, 1.65 * expected.Total());
    // Nothing pushes such a rocket sideways.
    EXPECT_LT(std::hypot(flow.totals.pressureForce.x, flow.totals.pressureForce.y), 0.05 * scale * (friction + pressure));
}

TEST_F(FlowSolveTest, PressureAloneMovesTheFluidAndCancelStops) {
    const auto pipe = Pipe(10.0, 14.0, 40.0);
    auto request = PipeRequest(pipe, Opening(1, LoadKind::FlowPressure, 2.0), Opening(2, LoadKind::FlowPressure, 0.0), {"Oil", 870.0, 100.0});
    std::atomic<bool> cancel = false;
    const auto run = RunStudy(request);
    ASSERT_TRUE(run) << run.error;
    for (const auto& opening : run.value.flow->totals.openings) {
        EXPECT_GT(opening.loadId == 1 ? opening.flow : -opening.flow, 0.0) << opening.loadId;
    }
    request.cancel = &cancel;
    request.onIteration = [&](int done, int) { cancel = done > 3; };
    const auto stopped = RunStudy(request);
    EXPECT_FALSE(stopped);
    EXPECT_TRUE(stopped.error.empty()) << stopped.error;
}

} // namespace
