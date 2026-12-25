#pragma once

// Parts that look as if a 3D scanner had measured them: even triangles whose points are a little off.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <random>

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

} // namespace spark3d::test
