// Short ways to describe studies, for the tests that compare their results with known answers.
#pragma once

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/simulation/study.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::tests {

using namespace spark3d::simulation;
using spark3d::kernel::FaceInfo;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;
using spark3d::kernel::Vec3;

inline constexpr double kPi = std::numbers::pi;

inline Material TestSteel() {
    Material m;
    m.name = "Test steel";
    m.youngMPa = 200000.0;
    m.poisson = 0.3;
    m.densityKgM3 = 8000.0;
    m.yieldMPa = 250.0;
    m.conductivityWmK = 50.0;
    m.expansionPerK = 1.2e-5;
    return m;
}

/// The IDs of the faces that fit. In these tests an ID is the index as text.
inline std::vector<std::string> Faces(const Shape& shape, const std::function<bool(const FaceInfo&)>& fits) {
    std::vector<std::string> out;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        if (fits(face)) {
            out.push_back(std::to_string(face.index));
        }
    }
    return out;
}

inline std::vector<std::string> FlatAt(const Shape& shape, double Vec3::*axis, double place) {
    return Faces(shape, [&](const FaceInfo& f) {
        return f.surfaceType == FaceSurfaceType::Plane && std::abs(f.centroid.*axis - place) < 1.0e-6 &&
               std::abs(f.normal.*axis) > 0.99;
    });
}

inline std::vector<std::string> Round(const Shape& shape) {
    return Faces(shape, [](const FaceInfo& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
}

inline Study NewStudy(StudyKind kind, double elementSize) {
    Study s;
    s.id = 1;
    s.name = "Study 1";
    s.kind = kind;
    s.bodyId = "body";
    s.material = TestSteel();
    s.elementSize = elementSize;
    return s;
}

inline Support& AddSupport(Study& s, SupportKind kind, std::vector<std::string> faces) {
    Support support;
    support.id = static_cast<int>(s.supports.size()) + 10;
    support.name = "Support " + std::to_string(support.id);
    support.kind = kind;
    support.faceIds = std::move(faces);
    s.supports.push_back(support);
    return s.supports.back();
}

inline Load& AddLoad(Study& s, LoadKind kind, double magnitude, std::vector<std::string> faces = {}) {
    Load load;
    load.id = static_cast<int>(s.loads.size()) + 50;
    load.name = "Load " + std::to_string(load.id);
    load.kind = kind;
    load.magnitude = magnitude;
    load.faceIds = std::move(faces);
    s.loads.push_back(load);
    return s.loads.back();
}

inline Load& Along(Load& load, Vec3 direction) {
    load.along = LoadDirection::Vector;
    load.direction = direction;
    return load;
}

inline RunRequest Request(const Shape& shape, const Study& study) {
    RunRequest r;
    r.study = study;
    r.shape = shape;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        r.faceIndices[std::to_string(face.index)] = face.index;
    }
    return r;
}

inline double Highest(const StudyResult& r, Quantity q, std::size_t step = 0) {
    return RangeOf(ValuesOf(r, step, q)).high.value;
}

/// The mean of a quantity over the nodes near a place.
inline double MeanNear(const StudyResult& r, Quantity q, const std::function<bool(const Vec3&)>& isNear) {
    const auto values = ValuesOf(r, 0, q);
    double sum = 0.0;
    int count = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (isNear(r.mesh.nodes[i])) {
            sum += values[i];
            ++count;
        }
    }
    EXPECT_GT(count, 0);
    return sum / count;
}

} // namespace spark3d::tests
