#include "area_layer.hpp"

#include "display_shape.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <vtkActor.h>
#include <vtkAppendPolyData.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <array>
#include <cstddef>

namespace spark3d::viewport {

AreaLayer::AreaLayer(vtkRenderer* renderer) : renderer_(renderer) {}

void AreaLayer::Set(const std::vector<AreaGeometry>& areas) {
    areas_ = areas;
    Draw();
}

void AreaLayer::Draw() {
    faces_.clear();
    vtkNew<vtkAppendPolyData> all;
    for (const auto& area : areas_) {
        const TopoDS_Shape face = CopyForDisplay(area.face);
        faces_.push_back(face.IsNull() ? TopoDS_Face() : TopoDS::Face(face));
        if (face.IsNull()) {
            continue;
        }
        vtkNew<IVtkTools_ShapeDataSource> source;
        source->SetShape(new IVtkOCC_Shape(face));
        source->Update();
        vtkNew<IVtkTools_DisplayModeFilter> shown;
        shown->SetInputConnection(source->GetOutputPort());
        shown->SetDisplayMode(DM_Shading);
        shown->Update();
        all->AddInputData(shown->GetOutput());
    }
    if (actor_) {
        renderer_->RemoveActor(actor_);
        actor_ = nullptr;
    }
    if (areas_.empty()) {
        return;
    }
    all->Update();
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(all->GetOutput());
    mapper->ScalarVisibilityOff();
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -1.0);
    actor_ = vtkSmartPointer<vtkActor>::New();
    actor_->SetMapper(mapper);
    actor_->PickableOff();
    actor_->GetProperty()->SetLighting(false);
    actor_->GetProperty()->SetColor(0.42, 0.62, 0.86);
    actor_->GetProperty()->SetOpacity(0.30);
    renderer_->AddActor(actor_);
}

const TopoDS_Face* AreaLayer::FaceOf(const SelectionInfo& item) const {
    for (std::size_t i = 0; i < areas_.size(); ++i) {
        if (areas_[i].sketchId == item.bodyId && areas_[i].index == item.occtIndex && !faces_[i].IsNull()) {
            return &faces_[i];
        }
    }
    return nullptr;
}

std::pair<SelectionInfo, double> AreaLayer::Pick(double x, double y) const {
    std::pair<SelectionInfo, double> best;
    const auto toWorld = [&](double z) {
        renderer_->SetDisplayPoint(x, y, z);
        renderer_->DisplayToWorld();
        std::array<double, 4> at{};
        renderer_->GetWorldPoint(at.data());
        return gp_Pnt(at[0] / at[3], at[1] / at[3], at[2] / at[3]);
    };
    const gp_Pnt from = toWorld(0.0);
    const gp_Pnt to = toWorld(1.0);
    double nearest = from.Distance(to);
    if (nearest <= 0.0) {
        return best;
    }
    const gp_Lin ray(from, gp_Dir(gp_Vec(from, to)));
    for (std::size_t i = 0; i < areas_.size(); ++i) {
        if (faces_[i].IsNull()) {
            continue;
        }
        IntCurvesFace_ShapeIntersector hits;
        hits.Load(faces_[i], 1.0e-7);
        hits.Perform(ray, 0.0, nearest);
        for (int hit = 1; hits.IsDone() && hit <= hits.NbPnt(); ++hit) {
            if (hits.WParameter(hit) < nearest) {
                nearest = hits.WParameter(hit);
                best = {AreaItem(areas_[i].sketchId, areas_[i].index), nearest};
            }
        }
    }
    return best;
}

} // namespace spark3d::viewport
