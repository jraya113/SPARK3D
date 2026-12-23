#pragma once

#include "spark3d/viewport/handle.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

class vtkActor;
class vtkRenderer;

namespace spark3d::viewport {

/// Draws the arrows of a command and works out what dragging them means.
class HandleLayer {
public:
    explicit HandleLayer(vtkRenderer* renderer);
    ~HandleLayer();
    HandleLayer(const HandleLayer&) = delete;
    HandleLayer& operator=(const HandleLayer&) = delete;

    void Set(const std::vector<Handle>& handles);
    [[nodiscard]] const std::vector<Handle>& Handles() const noexcept { return handles_; }
    /// Gives every arrow its size on the screen. Call it before each picture. `scale` is larger on
    /// a sharp screen.
    void Place(double scale);
    bool SetHover(const std::string& id);
    /// The arrow under a point in framebuffer pixels from the bottom left, or empty.
    [[nodiscard]] std::string Pick(double x, double y) const;
    /// The middle of an arrow in framebuffer pixels from the bottom left.
    [[nodiscard]] std::optional<std::array<double, 2>> MiddleOf(const std::string& id) const;
    /// The size of a pixel at the arrow, in the unit of its number.
    [[nodiscard]] double PixelSize(const std::string& id) const;

    /// Starts to drag the arrow at this point. False when there is none.
    bool Grab(double x, double y);
    [[nodiscard]] const std::string& Grabbed() const noexcept { return grabbed_; }
    /// The number after a drag to this point.
    [[nodiscard]] double DragTo(double x, double y);
    void Release() { grabbed_.clear(); }

private:
    [[nodiscard]] const Handle* Find(const std::string& id) const;
    /// The size of a pixel at a point, in mm.
    [[nodiscard]] double PixelAt(const kernel::Vec3& point) const;
    [[nodiscard]] std::array<double, 2> ToScreen(const kernel::Vec3& point) const;
    /// What the pointer means to a number: mm along the line, or degrees around the axis.
    [[nodiscard]] double Reading(const Handle& handle, double x, double y) const;
    void Color();

    vtkRenderer* renderer_;
    std::vector<Handle> handles_;
    std::vector<vtkSmartPointer<vtkActor>> actors_;
    double scale_ = 1.0;
    std::string hover_;
    std::string grabbed_;
    Handle held_; // As it was when the drag began. The command moves the arrow meanwhile.
    double startValue_ = 0.0;
    double startReading_ = 0.0;
    double lastReading_ = 0.0;
    double turned_ = 0.0; // Since the drag started, so that it can pass a full turn
};

} // namespace spark3d::viewport
