#pragma once

// Parts that look as if a 3D scanner had measured them: even triangles whose points are a little off.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <random>
#include <utility>

namespace spark3d::test {

/// Moves each point by an error of about this size. The same on every computer, unlike std::normal_distribution.
inline void Scatter(kernel::Triangles& mesh, double error, unsigned int seed = 7) {
    std::mt19937 numbers(seed);
    const auto next = [&numbers]() { return (static_cast<double>(numbers()) + 0.5) / 4294967296.0; };
    const auto draw = [&]() {
        const double first = next(); // One after the other, because C++ leaves the order within one product open
        const double second = next();
        return error * std::sqrt(-2.0 * std::log(first)) * std::cos(2.0 * std::numbers::pi * second);
    };
    for (auto& p : mesh.points) {
        p.x += draw();
        p.y += draw();
        p.z += draw();
    }
}

inline kernel::Triangles Scanned(const kernel::Shape& shape, double spacing, double error) {
    const auto coarse = kernel::MeshFromShape(shape, 0.002);
    EXPECT_TRUE(coarse.ok) << coarse.error;
    auto mesh = meshedit::RemeshMesh(coarse.value, spacing, true);
    EXPECT_TRUE(mesh.ok) << mesh.error;
    Scatter(mesh.value, error);
    return mesh.value;
}

/// A block of 60 x 40 x 20 with a hole of 16 through its middle.
inline kernel::Shape BlockWithHole() {
    using kernel::KernelAdapter;
    const auto block = KernelAdapter::MakeBox(60, 40, 20);
    const auto tool = KernelAdapter::MakeCylinder(8, 30);
    const auto placed = kernel::TranslateShape(tool.value, {30, 20, -5});
    const auto part = KernelAdapter::Boolean(block.value, placed.value, kernel::BooleanOp::Cut);
    EXPECT_TRUE(part.ok) << part.error;
    return part.value;
}

using Height = std::function<double(double, double)>;

/// Bends everywhere, and meets the sides of the block at edges.
inline double Wavy(double x, double y) { return 20.0 + 4.0 * std::sin(x / 16.0) * std::cos(y / 14.0) + 0.0008 * (x - 50.0) * (x - 50.0); }
/// Flat, with a hill that rises out of it without an edge
inline double Hill(double x, double y) {
    const double r = std::hypot(x - 45.0, y - 35.0) / 24.0;
    return r < 1.0 ? 20.0 + 7.0 * std::pow(1.0 - r * r, 3) : 20.0;
}

/// A block of 100 x 70 whose top is at `height`.
inline kernel::Triangles Block(const Height& height, double error, unsigned int seed, double spacing = 0.8) {
    using kernel::Vec3;
    kernel::Triangles mesh;
    const auto side = [&mesh](const std::function<Vec3(double, double)>& at, int nu, int nv, bool isTurned) {
        const auto first = static_cast<std::uint32_t>(mesh.points.size());
        for (int i = 0; i <= nu; ++i) {
            for (int j = 0; j <= nv; ++j) {
                Vec3 p = at(static_cast<double>(i) / nu, static_cast<double>(j) / nv);
                for (double* c : {&p.x, &p.y, &p.z}) {
                    *c = std::round(*c * 1.0e7) / 1.0e7; // So that the sides share their points
                }
                mesh.points.push_back(p);
            }
        }
        for (int i = 0; i < nu; ++i) {
            for (int j = 0; j < nv; ++j) {
                const auto a = first + static_cast<std::uint32_t>(i * (nv + 1) + j), b = a + static_cast<std::uint32_t>(nv) + 1;
                std::array<std::uint32_t, 3> one{a, b, b + 1}, two{a, b + 1, a + 1};
                if (isTurned) {
                    std::swap(one[1], one[2]);
                    std::swap(two[1], two[2]);
                }
                mesh.corners.push_back(one);
                mesh.corners.push_back(two);
            }
        }
    };
    const int nx = static_cast<int>(100 / spacing), ny = static_cast<int>(70 / spacing + 0.5), nz = static_cast<int>(20 / spacing);
    side([&](double u, double v) { return Vec3{100 * u, 70 * v, height(100 * u, 70 * v)}; }, nx, ny, false);
    side([&](double u, double v) { return Vec3{100 * u, 70 * v, 0}; }, nx, ny, true);
    for (const double s : {0.0, 1.0}) {
        side([&](double u, double v) { return Vec3{100 * u, 70 * s, v * height(100 * u, 70 * s)}; }, nx, nz, s > 0.5);
        side([&](double u, double v) { return Vec3{100 * s, 70 * u, v * height(100 * s, 70 * u)}; }, ny, nz, s < 0.5);
    }
    mesh = kernel::JoinCorners(mesh);
    if (error > 0.0) {
        Scatter(mesh, error, seed);
    }
    return mesh;
}

} // namespace spark3d::test
