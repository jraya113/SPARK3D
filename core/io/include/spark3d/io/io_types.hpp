#pragma once

#include "spark3d/io/step_annotation.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::io {

struct ColorRGBA {
    double r = 0.76;
    double g = 0.80;
    double b = 0.85;
    double a = 1.0;
};

struct PmiAnnotation {
    std::string name;
    std::string text;
};

struct AssemblyNode {
    std::string name;
    kernel::Shape shape;
    ColorRGBA color{};
    bool hasColor = false;
    std::vector<PmiAnnotation> pmi;
    std::vector<AssemblyNode> children;
};

struct AssemblyDocument {
    std::string name = "SPARK3D_Assembly";
    std::vector<AssemblyNode> roots;
    std::vector<StepAnnotation> annotations; // Only in STEP files of AP242
};

enum class StepSchema {
    AP203,
    AP214,
    AP242,
};

struct TriangleMesh {
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<std::uint32_t, 3>> triangles;

    [[nodiscard]] bool Empty() const noexcept { return triangles.empty(); }
};

/// One object of a mesh file, in millimeters and with Z up.
struct MeshPart {
    std::string name;
    kernel::Triangles mesh;
};

/// How closely triangles follow a curved face.
struct MeshOptions {
    double linearDeflection = 0.1; // Largest distance, in millimeters
    double angularDeflection = 0.35; // Largest turn from one triangle to the next, in radians
};

struct Polyline2D {
    std::vector<kernel::Vec2> points;
    bool closed = false;
};

struct Drawing2D {
    std::vector<Polyline2D> visibleSharp;
    std::vector<Polyline2D> visibleSmooth;
    std::vector<Polyline2D> visibleOutline;
    std::vector<Polyline2D> hiddenSharp;
    std::vector<Polyline2D> hiddenSmooth;
    std::vector<Polyline2D> hiddenOutline;
    kernel::Vec2 minPt{};
    kernel::Vec2 maxPt{};
};

enum class OrthoView {
    Front,
    Back,
    Left,
    Right,
    Top,
    Bottom,
    Isometric,
};

struct Sketch2DSegment {
    kernel::Vec2 start{};
    kernel::Vec2 end{};
    std::string layer;
};

struct Sketch2DData {
    std::vector<Sketch2DSegment> segments;
    std::vector<Polyline2D> polylines;
};

struct ExportOptions {
    StepSchema stepSchema = StepSchema::AP242;
    double linearDeflection = 0.1;
    double angularDeflection = 0.35;
    bool binary = true;
};

} // namespace spark3d::io
