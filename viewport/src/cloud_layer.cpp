#include "cloud_layer.hpp"

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkFloatArray.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkTypeInt64Array.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cstdint>
#include <numeric>

namespace spark3d::viewport {

struct CloudLayer::Impl {
    struct Entry {
        PointCloudGeometry cloud; // Keeps the points that VTK reads
        vtkSmartPointer<vtkActor> actor;
    };
    vtkRenderer* renderer = nullptr;
    std::vector<Entry> entries;
    std::vector<vtkSmartPointer<vtkPlane>> planes;
    bool either = false;

    void ApplyCut(vtkActor* actor) const {
        Cut cut;
        cut.planes.assign(planes.begin(), planes.end());
        cut.either = either;
        CutActor(actor, cut);
    }

    [[nodiscard]] static vtkSmartPointer<vtkActor> ActorOf(const PointCloudGeometry& cloud) {
        const auto count = static_cast<vtkIdType>(cloud.points->size());
        vtkNew<vtkFloatArray> places;
        places->SetNumberOfComponents(3);
        // VTK only reads them, and does not free them.
        places->SetArray(const_cast<float*>(cloud.points->front().data()), 3 * count, 1);
        vtkNew<vtkPoints> points;
        points->SetData(places);
        // One cell with all points takes far less memory than a cell for each.
        vtkNew<vtkTypeInt64Array> ids;
        ids->SetNumberOfValues(count);
        std::iota(ids->GetPointer(0), ids->GetPointer(0) + count, vtkTypeInt64{0});
        vtkNew<vtkTypeInt64Array> ends;
        ends->InsertNextValue(0);
        ends->InsertNextValue(count);
        vtkNew<vtkCellArray> cells;
        cells->SetData(ends, ids);
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetVerts(cells);
        if (cloud.colors && cloud.colors->size() == cloud.points->size()) {
            vtkNew<vtkUnsignedCharArray> colors;
            colors->SetNumberOfComponents(3);
            colors->SetArray(const_cast<std::uint8_t*>(cloud.colors->front().data()), 3 * count, 1);
            data->GetPointData()->SetScalars(colors);
        }
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        auto actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        actor->PickableOff();
        actor->GetProperty()->SetLighting(false);
        actor->GetProperty()->SetColor(0.35, 0.45, 0.6);
        return actor;
    }
};

CloudLayer::CloudLayer(vtkRenderer* renderer) : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
}

CloudLayer::~CloudLayer() {
    Set({});
}

void CloudLayer::Set(const std::vector<PointCloudGeometry>& clouds) {
    std::vector<Impl::Entry> next;
    for (const auto& cloud : clouds) {
        if (!cloud.points || cloud.points->empty()) {
            continue;
        }
        const auto old = std::find_if(impl_->entries.begin(), impl_->entries.end(), [&](const auto& entry) {
            return entry.actor && entry.cloud.points == cloud.points && entry.cloud.colors == cloud.colors;
        });
        vtkSmartPointer<vtkActor> actor;
        if (old != impl_->entries.end()) {
            actor = old->actor;
            old->actor = nullptr;
        } else {
            actor = Impl::ActorOf(cloud);
            impl_->ApplyCut(actor);
            impl_->renderer->AddActor(actor);
        }
        const auto& [o, z, x] = cloud.place;
        const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
        vtkNew<vtkMatrix4x4> matrix;
        const double s = cloud.scale;
        const double rows[16] = {s * x.x, s * y.x, s * z.x, o.x, s * x.y, s * y.y, s * z.y, o.y, s * x.z, s * y.z, s * z.z, o.z, 0, 0, 0, 1};
        matrix->DeepCopy(rows);
        actor->SetUserMatrix(matrix);
        actor->GetProperty()->SetPointSize(static_cast<float>(cloud.pointSize));
        next.push_back({cloud, std::move(actor)});
    }
    for (const auto& entry : impl_->entries) {
        if (entry.actor) {
            impl_->renderer->RemoveActor(entry.actor);
        }
    }
    impl_->entries = std::move(next);
}

void CloudLayer::SetCut(const Cut& cut) {
    impl_->planes.assign(cut.planes.begin(), cut.planes.end());
    impl_->either = cut.either;
    for (const auto& entry : impl_->entries) {
        impl_->ApplyCut(entry.actor);
    }
}

} // namespace spark3d::viewport
