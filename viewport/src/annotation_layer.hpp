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

namespace spark3d::viewport {

/// Draws what is annotated on the model, each annotation in its own plane.
class AnnotationLayer {
public:
    explicit AnnotationLayer(vtkRenderer* renderer);
    ~AnnotationLayer();
    AnnotationLayer(const AnnotationLayer&) = delete;
    AnnotationLayer& operator=(const AnnotationLayer&) = delete;

    void Set(const std::vector<drawing::ModelAnnotation>& annotations);
    /// Turns the texts that would be mirrored or upside down for the camera. Call it before each picture.
    void FaceCamera();
    void Select(int id);
    void SetInk(const std::array<double, 3>& ink);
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
        drawing::ModelAnnotation annotation; // As it was set
        drawing::Frame frame{};              // That it is drawn in now
        int id = 0;
        bool isWeld = false;
        kernel::Vec3 at{};
        kernel::Vec3 normal{};
        std::vector<std::pair<kernel::Vec3, kernel::Vec3>> lines;
        std::vector<std::array<kernel::Vec3, 4>> boxes; // Around the texts
        vtkSmartPointer<vtkActor> actor; // Lines, filled shapes, and texts
        vtkSmartPointer<vtkActor> weld; // Null without one
    };
    void Build(const drawing::ModelAnnotation& annotation);
    [[nodiscard]] drawing::Frame FrameNow(const drawing::ModelAnnotation& annotation, const drawing::Frame& before) const;
    /// Draws the annotation into an empty item.
    void Draw(Item& item);
    void Remove(const Item& item);
    void Color(Item& item) const;
    void CutWeld(const Item& item) const;
    void Show(const Item& item) const;

    vtkRenderer* renderer_;
    std::vector<Item> items_;
    int selected_ = 0;
    std::array<double, 3> ink_{0.05, 0.16, 0.42};
    Cut cut_;
    bool othersShown_ = true;
    bool weldsShown_ = true;
};

} // namespace spark3d::viewport
