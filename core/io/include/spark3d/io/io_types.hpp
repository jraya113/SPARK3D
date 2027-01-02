#pragma once

#include "spark3d/io/step_annotation.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spark3d::io {

/// As a screen shows it (sRGB), from 0 to 1.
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
    std::string material{}; // Its name, or nothing
    double density = 0.0;   // Of the material in kg/m3, or 0
};

struct AssemblyDocument {
    std::string name = "SPARK3D_Assembly";
    std::vector<AssemblyNode> roots;
    std::vector<StepAnnotation> annotations; // Only in STEP files of AP242, as the next two
    std::vector<StepView> views{};
    StepProduct product{}; // Of a file with one part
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

/// A circle, arc, ellipse or spline of a drawing file.
struct Sketch2DCurve {
    kernel::ProfileCurve curve;
    std::string layer;
};

struct Sketch2DPoint {
    kernel::Vec2 at{};
    std::string layer;
};

enum class TextAcross { Left, Center, Right };
enum class TextUp { Baseline, Bottom, Middle, Top };

/// Words of a drawing file, also of a dimension
struct Sketch2DText {
    std::string words; // UTF-8 without formatting. Lines end with "\n"
    kernel::Vec2 at{};
    double height = 0.0;       // Of a capital letter
    double angleDegrees = 0.0; // Of the lines, counterclockwise from X
    TextAcross across = TextAcross::Left; // Which point of the text `at` is
    TextUp up = TextUp::Baseline;
    std::string layer;
};

/// Texts and dimensions of a drawing file
enum class DrawingNotes {
    LeaveOut, // For a sketch, whose lines are all to be cut or extruded
    Read,     // To show the drawing as it looks: fills `texts`, and the lines and arrows of dimensions are among the others
};

/// What a 2D drawing file holds, in the units of the file.
struct Sketch2DData {
    std::vector<Sketch2DSegment> segments;
    std::vector<Polyline2D> polylines;
    std::vector<Sketch2DCurve> curves;
    std::vector<Sketch2DPoint> points;
    std::vector<Sketch2DText> texts; // Only with DrawingNotes::Read
    double millimetersPerUnit = 0.0;    // 0 when the file does not say
    std::map<std::string, int> skipped; // How many of what else is in the file, such as TEXT
};

struct ExportOptions {
    StepSchema stepSchema = StepSchema::AP242;
    double linearDeflection = 0.1;
    double angularDeflection = 0.35;
    bool binary = true;
};

} // namespace spark3d::io
