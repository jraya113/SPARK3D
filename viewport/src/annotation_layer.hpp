#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

class vtkActor;
class vtkPlane;
class vtkRenderer;
class vtkTextActor3D;

namespace spark3d::viewport {

/// Draws what is annotated on the model, each annotation in its own plane.
class AnnotationLayer {
public:
    explicit AnnotationLayer(vtkRenderer* renderer);
    ~AnnotationLayer();
    AnnotationLayer(const AnnotationLayer&) = delete;
    AnnotationLayer& operator=(const AnnotationLayer&) = delete;

    void Set(const std::vector<drawing::ModelAnnotation>& annotations);
    void Select(int id);
    /// Welds end at this plane. Null shows them whole.
    void SetCut(vtkPlane* plane);

    struct Hit {
        int id = 0; // 0 for none
        kernel::Vec3 at{};
    };
    /// The annotation whose text or lines are within `reach` of a point, in framebuffer pixels.
    [[nodiscard]] Hit Pick(double x, double y, double reach) const;
    /// The point of the plane of an annotation that is under a point given in framebuffer pixels.
    [[nodiscard]] std::optional<kernel::Vec3> OnPlane(int id, double x, double y) const;

private:
    struct Item {
        int id = 0;
        kernel::Vec3 at{};
        kernel::Vec3 normal{};
        std::vector<std::pair<kernel::Vec3, kernel::Vec3>> lines;
        std::vector<std::array<kernel::Vec3, 4>> boxes; // Around the texts
        vtkSmartPointer<vtkActor> actor;
        vtkSmartPointer<vtkActor> weld; // Null without one
        std::vector<vtkSmartPointer<vtkTextActor3D>> texts;
    };
    void Build(const drawing::ModelAnnotation& annotation);
    void Color(Item& item) const;
    void Cut(const Item& item) const;

    vtkRenderer* renderer_;
    std::vector<Item> items_;
    int selected_ = 0;
    vtkPlane* cut_ = nullptr;
};

} // namespace spark3d::viewport
