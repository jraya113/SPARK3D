#include "scene_marks.hpp"

#include <vtkActor.h>
#include <vtkActor2D.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCoordinate.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPolyDataMapper2D.h>
#include <vtkProperty.h>
#include <vtkProperty2D.h>
#include <vtkUnsignedCharArray.h>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <tuple>

namespace spark3d::viewport {

vtkSmartPointer<vtkActor> MakeFrames(const std::vector<kernel::Plane3>& places, double length) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkUnsignedCharArray> colors;
    colors->SetNumberOfComponents(3);
    for (const auto& place : places) {
        const auto& x = place.xDir;
        const auto& z = place.normal;
        const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
        const auto& o = place.origin;
        const vtkIdType start = points->InsertNextPoint(o.x, o.y, o.z);
        for (const auto& [axis, color, factor] : {std::tuple{x, std::array{214, 48, 49}, 1.0}, std::tuple{y, std::array{39, 158, 80}, 1.0},
                                                  std::tuple{z, std::array{21, 101, 216}, 1.5}}) { // Z is the axis of a joint.
            const double reach = length * factor;
            const vtkIdType end = points->InsertNextPoint(o.x + axis.x * reach, o.y + axis.y * reach, o.z + axis.z * reach);
            lines->InsertNextCell({start, end});
            colors->InsertNextTuple3(color[0], color[1], color[2]);
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetLines(lines);
    data->GetCellData()->SetScalars(colors);
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->GetProperty()->SetLineWidth(3.0);
    actor->GetProperty()->LightingOff();
    actor->PickableOff();
    return actor;
}

std::array<vtkSmartPointer<vtkActor2D>, 2> MakeCenterMark(const kernel::Vec3& at, double radius) {
    std::array<vtkSmartPointer<vtkActor2D>, 2> mark;
    constexpr int kSteps = 12;      // Of a quarter
    for (std::size_t dark = 0; dark < 2; ++dark) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> sectors;
        for (int quarter = dark == 1 ? 0 : 1; quarter < 4; quarter += 2) {
            std::vector<vtkIdType> corners{points->InsertNextPoint(0.0, 0.0, 0.0)};
            for (int i = 0; i <= kSteps; ++i) {
                const double angle = 0.5 * std::numbers::pi * (quarter + static_cast<double>(i) / kSteps);
                corners.push_back(points->InsertNextPoint(radius * std::cos(angle), radius * std::sin(angle), 0.0));
            }
            sectors->InsertNextCell(static_cast<vtkIdType>(corners.size()), corners.data());
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetPolys(sectors);
        vtkNew<vtkPolyDataMapper2D> mapper;
        mapper->SetInputData(data);
        auto actor = vtkSmartPointer<vtkActor2D>::New();
        actor->SetMapper(mapper);
        actor->GetPositionCoordinate()->SetCoordinateSystemToWorld();
        actor->GetPositionCoordinate()->SetValue(at.x, at.y, at.z);
        const double shade = dark == 1 ? 0.08 : 1.0;
        actor->GetProperty()->SetColor(shade, shade, shade);
        actor->PickableOff();
        mark[dark] = actor;
    }
    return mark;
}

} // namespace spark3d::viewport
