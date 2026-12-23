#pragma once

#include "actor_cut.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

class vtkActor;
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
    /// Welds end where the bodies are cut open.
    void SetCut(const Cut& cut);
    /// Leaves out the welds, or everything else.
    void SetShown(bool others, bool welds);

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
        bool isWeld = false;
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
    void CutWeld(const Item& item) const;
    void Show(const Item& item) const;

    vtkRenderer* renderer_;
    std::vector<Item> items_;
    int selected_ = 0;
    Cut cut_;
    bool othersShown_ = true;
    bool weldsShown_ = true;
};

} // namespace spark3d::viewport
