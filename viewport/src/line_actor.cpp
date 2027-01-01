#include "line_actor.hpp"

#include <vtkCellArray.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>

namespace spark3d::viewport {

LineActor::LineActor() {
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->VisibilityOff();
    actor->GetProperty()->SetLighting(false);
}

void LineActor::SetLines(const std::vector<std::vector<kernel::Vec3>>& lines) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    for (const auto& line : lines) {
        cells->InsertNextCell(static_cast<int>(line.size()));
        for (const auto& p : line) {
            cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetLines(cells);
    mapper->SetInputData(data);
}

void LineActor::SetDots(const std::vector<kernel::Vec3>& dots) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    for (const auto& p : dots) {
        cells->InsertNextCell(1);
        cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetVerts(cells);
    mapper->SetInputData(data);
}

} // namespace spark3d::viewport
