#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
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
#include <string>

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
