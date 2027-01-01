#pragma once

#include "spark3d/viewport/model_scene.hpp"

#include <TopoDS_Face.hxx>
#include <vtkSmartPointer.h>

#include <utility>
#include <vector>

class vtkActor;
class vtkRenderer;

namespace spark3d::viewport {

/// The closed areas of sketches that can be picked.
class AreaLayer {
public:
    explicit AreaLayer(vtkRenderer* renderer);

    void Set(const std::vector<AreaGeometry>& areas);
    [[nodiscard]] const std::vector<AreaGeometry>& Areas() const noexcept { return areas_; }
    /// As drawn, one for each of them. Null for one that cannot be drawn.
    [[nodiscard]] const std::vector<TopoDS_Face>& Faces() const noexcept { return faces_; }
    [[nodiscard]] const TopoDS_Face* FaceOf(const SelectionInfo& item) const;
    /// The nearest area under a point, and how far it is.
    [[nodiscard]] std::pair<SelectionInfo, double> Pick(double x, double y) const;

private:
    void Draw();

    vtkSmartPointer<vtkRenderer> renderer_;
    std::vector<AreaGeometry> areas_;
    std::vector<TopoDS_Face> faces_;
    vtkSmartPointer<vtkActor> actor_;
};

} // namespace spark3d::viewport
