#pragma once

#include "line_actor.hpp"
#include "scene_body.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

class vtkActor;
class vtkFloatArray;
class vtkPoints;
class vtkRenderer;

namespace spark3d::viewport {

/// A shape that is shown in place of the bodies, such as one that the user is forming.
class StandInLayer {
public:
    explicit StandInLayer(vtkRenderer* renderer);

    /// `body` gives it its look, or null.
    void Set(const std::optional<StandIn>& standIn, const BodyRenderEntry* body);
    void Move(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals);
    [[nodiscard]] bool IsShown() const noexcept { return shown_.has_value(); }

private:
    /// Puts the points of the stand-in where they are now.
    void Place();
    /// Lines between points of the stand-in. They move along with its faces.
    void SetLines(LineActor& line, const std::vector<std::vector<std::uint32_t>>& paths,
                  const std::vector<std::array<std::uint8_t, 3>>& colors);

    vtkSmartPointer<vtkRenderer> renderer_;
    std::optional<StandIn> shown_;
    vtkSmartPointer<vtkActor> faces_;
    vtkSmartPointer<vtkPoints> points_;
    vtkSmartPointer<vtkFloatArray> normals_;
    std::array<LineActor, 3> lines_; // Edges, marks and strong marks
};

} // namespace spark3d::viewport
