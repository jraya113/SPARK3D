#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <vtkNew.h>
#include <vtkSmartPointer.h>

#include <array>
#include <optional>

class vtkActor;
class vtkRenderer;

namespace spark3d::viewport {

class OverlayProp;

/// The plane of a section with an arrow to move it, or with two knobs to turn it.
class SectionHandle {
public:
    explicit SectionHandle(vtkRenderer* renderer);
    ~SectionHandle();
    SectionHandle(const SectionHandle&) = delete;
    SectionHandle& operator=(const SectionHandle&) = delete;

    /// The origin of the plane is where the handle goes. `size` is the length of its sides in mm.
    void Set(const std::optional<kernel::Plane3>& plane, bool turns, double size);
    /// What is under a point given in framebuffer pixels from the bottom left.
    [[nodiscard]] SectionGrip Pick(double x, double y, double reach) const;
    /// Lights up one of them. False when it was lit already.
    bool SetHover(SectionGrip grip);
    /// Keeps the arrow at the same size on the screen. Called before each picture.
    void BeforeRender();

private:
    /// The two ends of the arrow, or the middle of a knob twice.
    [[nodiscard]] std::array<kernel::Vec3, 2> PlaceOf(SectionGrip grip) const;

    vtkRenderer* renderer_;
    std::optional<kernel::Plane3> plane_;
    bool turns_ = false;
    double size_ = 100.0;
    SectionGrip hover_ = SectionGrip::None;
    vtkSmartPointer<vtkActor> sheet_;
    vtkSmartPointer<vtkActor> border_;
    std::array<vtkSmartPointer<vtkActor>, 3> grips_; // Arrow, then the knobs
    vtkSmartPointer<OverlayProp> overlay_;
};

/// How far a drag from one point to another moves the plane along its normal in mm, or turns it in
/// degrees. The points are in framebuffer pixels from the bottom left. Empty when the view is along the
/// direction of the drag.
[[nodiscard]] std::optional<double> DragOfSection(vtkRenderer* renderer, const kernel::Plane3& start, SectionGrip grip,
                                                  const std::array<double, 2>& from, const std::array<double, 2>& to);

} // namespace spark3d::viewport
