#include "stand_in_layer.hpp"

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkFloatArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <cstddef>

namespace spark3d::viewport {

StandInLayer::StandInLayer(vtkRenderer* renderer) : renderer_(renderer) {
    lines_[1].actor->GetProperty()->SetLineWidth(2.0);
    lines_[2].actor->GetProperty()->SetLineWidth(5.0);
    for (const auto& line : lines_) {
        renderer->AddActor(line.actor);
    }
}

void StandInLayer::Set(const std::optional<StandIn>& standIn, const BodyRenderEntry* body) {
    if (faces_) {
        renderer_->RemoveActor(faces_);
        faces_ = nullptr;
    }
    const bool shown = standIn && !standIn->triangles.empty() && standIn->normals.size() == standIn->points.size();
    shown_ = shown ? standIn : std::nullopt;
    if (shown) {
        const auto count = static_cast<vtkIdType>(standIn->points.size());
        points_ = vtkSmartPointer<vtkPoints>::New();
        points_->SetNumberOfPoints(count);
        normals_ = vtkSmartPointer<vtkFloatArray>::New();
        normals_->SetNumberOfComponents(3);
        normals_->SetNumberOfTuples(count);
        Place();
        vtkNew<vtkCellArray> cells;
        for (const auto& triangle : standIn->triangles) {
            cells->InsertNextCell(3);
            for (const auto corner : triangle) {
                cells->InsertCellPoint(static_cast<vtkIdType>(corner));
            }
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points_);
        data->SetPolys(cells);
        data->GetPointData()->SetNormals(normals_);
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        mapper->ScalarVisibilityOff();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        faces_ = vtkSmartPointer<vtkActor>::New();
        faces_->SetMapper(mapper);
        faces_->PickableOff();
        if (body) {
            faces_->GetProperty()->DeepCopy(body->shadedActor->GetProperty());
            lines_[0].actor->GetProperty()->DeepCopy(body->edgeActor->GetProperty());
            lines_[0].actor->GetProperty()->SetLighting(false);
        }
        renderer_->AddActor(faces_);

        SetLines(lines_[0], standIn->edges, {});
        for (const bool strong : {false, true}) {
            std::vector<std::vector<std::uint32_t>> paths;
            std::vector<std::array<std::uint8_t, 3>> colors;
            for (const auto& mark : standIn->marks) {
                if (mark.strong == strong) {
                    paths.push_back({mark.from, mark.to});
                    colors.push_back(mark.color);
                }
            }
            SetLines(lines_[strong ? 2 : 1], paths, colors);
        }
    } else {
        for (auto& line : lines_) {
            line.actor->VisibilityOff();
        }
    }
}

void StandInLayer::Move(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals) {
    if (!shown_ || points.size() != shown_->points.size() || normals.size() != points.size()) {
        return;
    }
    shown_->points = points;
    shown_->normals = normals;
    Place();
}

void StandInLayer::Place() {
    for (std::size_t i = 0; i < shown_->points.size(); ++i) {
        points_->SetPoint(static_cast<vtkIdType>(i), shown_->points[i].data());
        normals_->SetTypedTuple(static_cast<vtkIdType>(i), shown_->normals[i].data());
    }
    points_->Modified();
    normals_->Modified();
}

void StandInLayer::SetLines(LineActor& line, const std::vector<std::vector<std::uint32_t>>& paths,
                            const std::vector<std::array<std::uint8_t, 3>>& colors) {
    vtkNew<vtkCellArray> cells;
    for (const auto& path : paths) {
        cells->InsertNextCell(static_cast<int>(path.size()));
        for (const auto point : path) {
            cells->InsertCellPoint(static_cast<vtkIdType>(point));
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points_);
    data->SetLines(cells);
    if (!colors.empty()) {
        vtkNew<vtkUnsignedCharArray> shades;
        shades->SetNumberOfComponents(3);
        for (const auto& color : colors) {
            shades->InsertNextTypedTuple(color.data());
        }
        data->GetCellData()->SetScalars(shades);
    }
    line.mapper->SetInputData(data);
    line.actor->SetVisibility(paths.empty() ? 0 : 1);
}

} // namespace spark3d::viewport
