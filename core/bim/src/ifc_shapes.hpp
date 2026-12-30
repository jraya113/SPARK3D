#pragma once

#include "ifc_styles.hpp"
#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"
#include "step_file.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::bim {

/// Where something is, and how it is turned and scaled.
struct Frame {
    Vec3 x{1.0, 0.0, 0.0};
    Vec3 y{0.0, 1.0, 0.0};
    Vec3 z{0.0, 0.0, 1.0};
    Vec3 origin{};

    [[nodiscard]] Vec3 Point(const Vec3& p) const;
    /// The frame that is given within this one
    [[nodiscard]] Frame Inside(const Frame& inner) const;
};

/// Reads the shapes in an IFC file. All lengths are in the unit of the file.
class IfcShapes {
public:
    /// With one unit of length of the file in meters, and one of angles in radians
    IfcShapes(const StepFile& step, double meter, double radian) : step_(step), styles_(step), meter_(meter), radian_(radian) {}

    /// Of an IfcObjectPlacement, in the whole project.
    [[nodiscard]] Frame PlacementOf(int id) const { return PlacementOf(id, 0); }
    /// Of an IfcProductDefinitionShape, within the placement of the object. Empty when nothing could be read.
    /// Triangles without a color of their own have one with opacity 0 until FillColors and SettleColors.
    [[nodiscard]] ElementMesh MeshOf(int id);
    /// The bars and pipes in that shape that are given by their middle line
    struct Rod {
        std::vector<Vec3> line;
        double radius = 0.0;
    };
    [[nodiscard]] const std::vector<Rod>& Rods() const noexcept { return rods_; }
    [[nodiscard]] const IfcStyles& Styles() const noexcept { return styles_; }
    [[nodiscard]] std::vector<Vec3> CurveOf(int id) { return CurveOf(id, 0); }

    /// The kinds of shape that were left out, and how many of each.
    [[nodiscard]] const std::map<std::string, int>& LeftOut() const noexcept { return leftOut_; }
    /// How many shapes were read without the parts that are cut off them.
    [[nodiscard]] int NotCut() const noexcept { return notCut_; }

private:
    // Points and frames
    [[nodiscard]] Frame PlacementOf(int id, int depth) const;
    [[nodiscard]] Vec3 Numbers(int id) const; // Of a point or a direction
    [[nodiscard]] Frame AxesOf(int id) const;
    [[nodiscard]] Frame OperatorOf(int id) const;
    // Curves and profiles, in ifc_profiles.cpp
    [[nodiscard]] std::vector<Vec3> CurveOf(int id, int depth);
    [[nodiscard]] std::vector<Vec3> IndexedCurve(const std::vector<StepValue>& values) const;
    [[nodiscard]] std::vector<Vec3> TrimmedCurve(const std::vector<StepValue>& values, int depth);
    [[nodiscard]] Loop LoopOf(int curve);
    [[nodiscard]] std::vector<Loop> ProfileOf(int id);
    [[nodiscard]] std::vector<Loop> SteelProfile(std::string_view type, const std::vector<StepValue>& values) const;
    // Solids
    void AddItems(int representation, const Frame& frame, ElementMesh& mesh, int depth);
    void AddItem(int id, const Frame& frame, ElementMesh& mesh, int depth);
    void AddShape(int id, const Frame& frame, ElementMesh& mesh, int depth);
    void AddExtrusion(int id, const Frame& frame, ElementMesh& mesh);
    void AddFaces(int shell, const Frame& frame, ElementMesh& mesh) const;
    void AddFaceSet(int id, const Frame& frame, ElementMesh& mesh) const;
    // In ifc_sweeps.cpp
    void AddSweptDisk(int id, const Frame& frame, ElementMesh& mesh);
    void AddRevolution(int id, const Frame& frame, ElementMesh& mesh);
    /// The triangles that are added next get this color.
    void Paint(ElementMesh& mesh, const std::optional<PartColor>& color) const;
    void AddBoundingBox(int id, const Frame& frame, ElementMesh& mesh) const;
    void LeaveOut(int id) { ++leftOut_[std::string(step_.TypeOf(id))]; }

    const StepFile& step_;
    IfcStyles styles_;
    double meter_ = 1.0;
    double radian_ = 1.0;
    std::vector<Rod> rods_;
    std::optional<PartColor> color_; // Of the shape that is read now
    std::map<std::string, int> leftOut_;
    int notCut_ = 0;
    int itemsLeft_ = 2'000'000; // Shapes that repeat each other could go on without an end
};

/// Gives the triangles without a color this one
void FillColors(ElementMesh& mesh, const std::optional<PartColor>& color);
/// The color with the largest area. When all triangles have the same one, `mesh.colors` becomes empty.
[[nodiscard]] std::optional<PartColor> SettleColors(ElementMesh& mesh);

} // namespace spark3d::bim
