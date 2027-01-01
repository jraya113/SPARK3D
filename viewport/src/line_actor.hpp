#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vtkActor.h>
#include <vtkPolyDataMapper.h>
#include <vtkSmartPointer.h>

#include <vector>

namespace spark3d::viewport {

/// Lines or dots that are drawn in one color, without light.
struct LineActor {
    vtkSmartPointer<vtkPolyDataMapper> mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    vtkSmartPointer<vtkActor> actor = vtkSmartPointer<vtkActor>::New();

    LineActor();

    void SetLines(const std::vector<std::vector<kernel::Vec3>>& lines);
    void SetDots(const std::vector<kernel::Vec3>& dots);
};

} // namespace spark3d::viewport
