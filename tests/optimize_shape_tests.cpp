// Lighter shapes are compared with what a beam and a bracket must look like, and the way that the
// cells bend with the textbook.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/optimize_shape.hpp"

#include "../core/simulation/src/cell_solver.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::simulation;
using spark3d::kernel::Axis3;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::FaceInfo;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Triangles;
using spark3d::kernel::Vec3;

std::vector<std::string> Faces(const Shape& shape, const std::function<bool(const FaceInfo&)>& fits) {
    std::vector<std::string> out;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (fits(face)) {
            out.push_back(std::to_string(face.index));
        }
    }
    return out;
}

/// Held on the left, and pushed down by 1 kN on the right.
RunRequest Bracket(const Shape& shape, double length) {
    RunRequest r;
    r.shape = shape;
    r.study.kind = StudyKind::Stress;
    r.study.bodyId = "body";
    r.study.material.name = "Test aluminum";
    r.study.material.youngMPa = 70000.0;
    r.study.material.densityKgM3 = 2700.0;
    r.study.material.yieldMPa = 270.0;
    Support support;
    support.id = 1;
    support.name = "Wall";
    support.faceIds = Faces(shape, [](const FaceInfo& f) { return std::abs(f.centroid.x) < 1.0e-6; });
    r.study.supports.push_back(support);
    Load load;
    load.id = 2;
    load.name = "Push";
    load.magnitude = 1000.0;
    load.along = LoadDirection::Vector;
    load.direction = {0, 0, -1};
    load.faceIds = Faces(shape, [length](const FaceInfo& f) { return std::abs(f.centroid.x - length) < 1.0e-6; });
    r.study.loads.push_back(load);
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        r.faceIndices[std::to_string(face.index)] = face.index;
    }
    return r;
}

double VolumeOf(const Triangles& mesh) {
    double sum = 0.0;
    for (const auto& t : mesh.corners) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        sum += (a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
    }
    return sum;
}

bool IsClosed(const Triangles& mesh) {
    std::map<std::pair<unsigned, unsigned>, int> edges;
    for (const auto& t : mesh.corners) {
        for (std::size_t i = 0; i < 3; ++i) {
            const unsigned a = t[i];
            const unsigned b = t[(i + 1) % 3];
            edges[std::minmax(a, b)] += a < b ? 1 : -1;
        }
    }
    return !mesh.corners.empty() && std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 0; });
}

TEST(CellSolverTest, AThinBeamBendsAsTheTextbookSays) {
    // 2 x 2 cells and 40 long
    const std::array count{40, 2, 2};
    std::vector<int> cells(160);
    for (int i = 0; i < 160; ++i) {
        cells[static_cast<std::size_t>(i)] = i;
    }
    CellSolver solver(count, 1.0, cells, 200000.0, 0.3);
    for (int y = 0; y <= 2; ++y) {
        for (int z = 0; z <= 2; ++z) {
            for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                for (int times = 0; times < 50; ++times) { // Stiff enough to count as fixed
                    solver.Hold({0.0, static_cast<double>(y), static_cast<double>(z)}, axis);
                }
            }
        }
    }
    solver.AddLoad({40.0, 1.0, 1.0}, {0, 0, -10});
    ASSERT_TRUE(solver.Solve(std::vector<double>(160, 1.0), 1.0e-8, nullptr));
    const double inertia = 16.0 / 12.0;
    const double bend = 10.0 * 64000.0 / (3.0 * 200000.0 * inertia) + 10.0 * 40.0 / (5.0 / 6.0 * 76923.0 * 4.0);
    EXPECT_NEAR(solver.Work() / 10.0, bend, 0.03 * bend);
    // Half of the cells lie above the middle. Their middle is 0.5 mm away from it.
    EXPECT_NEAR(solver.CellStress()[20], 10.0 * 19.5 * 0.5 / inertia, 3.0);
}

TEST(OptimizeShapeTest, ABeamTurnsIntoAFrameThatIsStifferThanAThinnerBeam) {
    const Shape beam = KernelAdapter::MakeBox(120.0, 16.0, 40.0).value;
    ShapeOptions options;
    options.shares = {0.3, 0.6};
    options.cells = 12000;
    options.mirrored = {false, true, false};
    std::size_t last = 0;
    options.onProgress = [&last](std::size_t shape, double) { last = shape; };
    const auto made = OptimizeShape(Bracket(beam, 120.0), options);
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(last, 1U);
    ASSERT_EQ(made.value.shapes.size(), 2U);
    EXPECT_NEAR(made.value.massBefore, 120.0 * 16.0 * 40.0 * 2.7e-6, 1.0e-6);
    for (const auto& shape : made.value.shapes) {
        SCOPED_TRACE(shape.share);
        EXPECT_NEAR(shape.massKg / made.value.massBefore, shape.share, 0.05);
        EXPECT_TRUE(IsClosed(shape.surface));
        EXPECT_NEAR(VolumeOf(shape.surface) * 2.7e-6, shape.massKg, 0.01 * shape.massKg);
        // A beam that is only made narrower loses stiffness in step with its mass.
        EXPECT_GT(shape.stiffness, 1.25 * shape.share);
        EXPECT_LT(shape.stiffness, 1.0);
        EXPECT_GT(shape.safety, 1.0);
        double low = 1.0e9;
        double high = -1.0e9;
        double lowest = 1.0e9;
        double highest = -1.0e9;
        for (const auto& p : shape.surface.points) {
            low = std::min(low, p.x);
            high = std::max(high, p.x);
            lowest = std::min(lowest, p.z);
            highest = std::max(highest, p.z);
        }
        EXPECT_NEAR(low, 0.0, 1.0e-3); // Both ends stay where they are.
        EXPECT_NEAR(high, 120.0, 1.0e-3);
        EXPECT_NEAR(lowest, 0.0, 0.05);
        EXPECT_NEAR(highest, 40.0, 0.05);
    }
    EXPECT_LT(made.value.shapes[0].stiffness, made.value.shapes[1].stiffness);
    EXPECT_LT(made.value.shapes[0].safety, made.value.safetyBefore);
}

TEST(OptimizeShapeTest, CutsStraightThroughLikeASaw) {
    const Shape beam = KernelAdapter::MakeBox(120.0, 16.0, 40.0).value;
    ShapeOptions options;
    options.shares = {0.45};
    options.cells = 10000;
    options.through = 1;
    const auto made = OptimizeShape(Bracket(beam, 120.0), options);
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.shapes.size(), 1U);
    const auto& shape = made.value.shapes.front();
    EXPECT_FALSE(shape.hollow);
    EXPECT_GT(shape.stiffness, 0.5);
    EXPECT_LT(shape.stiffness, 0.7);
    // Every surface either lies in one of the two sides or runs along the cut.
    double along = 0.0;
    double sides = 0.0;
    double slanted = 0.0;
    for (const auto& t : shape.surface.corners) {
        const Vec3& a = shape.surface.points[t[0]];
        const Vec3& b = shape.surface.points[t[1]];
        const Vec3& c = shape.surface.points[t[2]];
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
        const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
        const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        const double area = 0.5 * std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        const double tilt = area > 0.0 ? std::abs(0.5 * n.y / area) : 0.0;
        (tilt > 0.9 ? sides : tilt < 0.3 ? along : slanted) += area;
    }
    EXPECT_NEAR(sides, 2.0 * 0.45 * 4800.0, 0.12 * 4800.0);
    EXPECT_LT(slanted, 0.06 * (along + sides));
}

TEST(OptimizeShapeTest, SaysWhyItCannotStart) {
    const Shape beam = KernelAdapter::MakeBox(60.0, 10.0, 20.0).value;
    ShapeOptions options;
    options.cells = 3000;
    auto r = Bracket(beam, 60.0);
    r.study.kind = StudyKind::Vibration;
    EXPECT_FALSE(OptimizeShape(r, options));

    r = Bracket(beam, 60.0);
    r.study.loads[0].kind = LoadKind::Gravity;
    EXPECT_NE(OptimizeShape(r, options).error.find("weight"), std::string::npos);

    r = Bracket(beam, 60.0);
    r.study.supports[0].kind = SupportKind::Displacement;
    r.study.supports[0].displacement = {0.0, 0.0, 1.0};
    EXPECT_NE(OptimizeShape(r, options).error.find("Wall"), std::string::npos);

    r = Bracket(beam, 60.0);
    options.keptFaces = {"99"};
    EXPECT_FALSE(OptimizeShape(r, options));
    options.keptFaces.clear();
    options.shares = {0.05};
    EXPECT_NE(OptimizeShape(r, options).error.find("take"), std::string::npos);

    std::atomic<bool> cancel = true;
    r.cancel = &cancel;
    options.shares = {0.5};
    const auto stopped = OptimizeShape(r, options);
    EXPECT_FALSE(stopped);
    EXPECT_TRUE(stopped.error.empty());
}

TEST(OptimizeShapeTest, ALargeThinFrameIsRefused) {
    const double length = 4000.0;
    auto frame = KernelAdapter::MakeBox(length, 10, 10).value;
    for (const auto& bar : {KernelAdapter::MakeBox(10, length, 10).value, KernelAdapter::MakeBox(10, 10, length).value}) {
        const auto joined = KernelAdapter::Boolean(frame, bar, BooleanOp::Fuse);
        ASSERT_TRUE(joined) << joined.error;
        frame = joined.value;
    }
    const auto out = OptimizeShape(Bracket(frame, length), {});
    ASSERT_FALSE(out);
    EXPECT_NE(out.error.find("too thin"), std::string::npos) << out.error;
}

} // namespace
