#pragma once

#include "spark3d/kernel/kernel_types.hpp"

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

// --- v0.5.0 Multi-Sheet Associative 2D Drawings ---
enum class DrawingViewType {
    Orthographic,
    Section,
    Detail,
};

enum class DimensionType {
    LinearHorizontal,
    LinearVertical,
    LinearAligned,
    Radial,
    Angular,
};

struct Centerline2D {
    kernel::Vec2 start{};
    kernel::Vec2 end{};
};

struct AssociativeDimension {
    std::string id;
    DimensionType type = DimensionType::LinearHorizontal;
    /// Optional associative binding ("bbox_width", "bbox_height", "bbox_radius", or "manual").
    std::string binding = "bbox_width";
    kernel::Vec2 p1{};
    kernel::Vec2 p2{};
    kernel::Vec2 textPos{};
    double value = 0.0;
    std::string unit = "mm";
    std::string label;
};

struct TitleBlock {
    std::string title = "SPARK3D Drawing";
    std::string partNumber = "P-0001";
    std::string revision = "A";
    std::string author = "Engineer";
    std::string scale = "1:1";
    std::string material = "Aluminum 6061";
    std::string date = "2026-12-20";
    int sheetNumber = 1;
    int totalSheets = 1;
};

struct DrawingView {
    std::string id;
    std::string label;
    DrawingViewType type = DrawingViewType::Orthographic;
    OrthoView orthoView = OrthoView::Front;
    kernel::Vec2 sheetPosition{100.0, 150.0};
    double scale = 1.0;
    kernel::Plane3 sectionPlane{};
    std::string parentViewId;
    kernel::Vec2 detailCenter{};
    double detailRadius = 15.0;
    Drawing2D geometry{};
    std::vector<Centerline2D> centerlines;
    std::vector<AssociativeDimension> dimensions;
};

struct DrawingSheet {
    std::string id;
    std::string name = "Sheet 1";
    double widthMm = 420.0;  // A3 landscape
    double heightMm = 297.0;
    TitleBlock titleBlock{};
    std::vector<DrawingView> views;
};

struct DrawingDocument {
    std::string id = "dwg_1";
    std::string title = "SPARK3D Engineering Drawing";
    std::vector<DrawingSheet> sheets;
};

} // namespace spark3d::io
