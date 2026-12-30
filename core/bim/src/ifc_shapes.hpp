#pragma once

#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"
#include "step_file.hpp"

#include <map>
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
    explicit IfcShapes(const StepFile& step) : step_(step) {}
    /// One angle unit of the file, in radians.
    void SetAngleUnit(double radian) { radian_ = radian; }

    /// Of an IfcObjectPlacement, in the whole project.
    [[nodiscard]] Frame PlacementOf(int id) const { return PlacementOf(id, 0); }
    /// Of an IfcProductDefinitionShape, within the placement of the object. Empty when nothing could be read.
    [[nodiscard]] ElementMesh MeshOf(int id);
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
    void AddExtrusion(int id, const Frame& frame, ElementMesh& mesh);
    void AddFaces(int shell, const Frame& frame, ElementMesh& mesh) const;
    void AddFaceSet(int id, const Frame& frame, ElementMesh& mesh) const;
    void AddBoundingBox(int id, const Frame& frame, ElementMesh& mesh) const;
    void LeaveOut(int id) { ++leftOut_[std::string(step_.TypeOf(id))]; }

    const StepFile& step_;
    double radian_ = 1.0;
    std::map<std::string, int> leftOut_;
    int notCut_ = 0;
    int itemsLeft_ = 2'000'000; // Shapes that repeat each other could go on without an end
};

} // namespace spark3d::bim
