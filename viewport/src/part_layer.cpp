#include "part_layer.hpp"

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCellPicker.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPropCollection.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

constexpr std::array<std::uint8_t, 3> kSelected{255, 140, 0};
constexpr double kSharp = 0.94; // Cosine of the smallest angle between faces that has a line

using Point = std::array<float, 3>;
using Edges = std::vector<std::pair<Point, Point>>;

std::array<double, 3> NormalOf(const Point& a, const Point& b, const Point& c) {
    const std::array<double, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const std::array<double, 3> v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    std::array<double, 3> n{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const double length = std::hypot(n[0], n[1], n[2]);
    if (length > 0.0) {
        for (double& each : n) {
            each /= length;
        }
    }
    return n;
}

/// The lines along the bends and the borders of a part. Its faces may have corners of their own at the same place.
Edges EdgesOf(const ColoredPart& part) {
    struct Seen {
        std::array<double, 3> normal{};
        bool isLine = true; // Until a second face goes on flat
    };
    std::map<std::pair<Point, Point>, Seen> edges;
    for (const auto& triangle : part.triangles) {
        const std::array corners{part.points[triangle[0]], part.points[triangle[1]], part.points[triangle[2]]};
        const auto normal = NormalOf(corners[0], corners[1], corners[2]);
        for (std::size_t i = 0; i < 3; ++i) {
            const auto ends = std::minmax(corners[i], corners[(i + 1) % 3]);
            const auto [at, isNew] = edges.try_emplace({ends.first, ends.second}, Seen{normal, true});
            if (!isNew) {
                const auto& other = at->second.normal;
                at->second.isLine = normal[0] * other[0] + normal[1] * other[1] + normal[2] * other[2] < kSharp;
            }
        }
    }
    Edges out;
    for (const auto& [ends, seen] : edges) {
        if (seen.isLine) {
            out.push_back(ends);
        }
    }
    return out;
}

} // namespace

struct PartLayer::Impl {
    /// All solid parts, or all that let light through, as one actor: thousands of actors would be slow.
    struct Faces {
        vtkSmartPointer<vtkActor> actor;
        std::vector<std::size_t> partOf; // By triangle
    };
    vtkRenderer* renderer = nullptr;
    ColoredParts shown;
    std::array<Faces, 2> faces;
    vtkSmartPointer<vtkActor> lines;
    std::unordered_map<const ColoredPart*, Edges> edges; // Of the parts in `shown`. They take the longest to find.
    std::vector<vtkSmartPointer<vtkPlane>> planes;
    bool either = false;

    void ApplyCut() const {
        Cut cut;
        cut.planes.assign(planes.begin(), planes.end());
        cut.either = either;
        for (vtkActor* actor : {faces[0].actor.Get(), faces[1].actor.Get(), lines.Get()}) {
            if (actor) {
                CutActor(actor, cut);
            }
        }
    }

    void Clear() {
        for (auto& each : faces) {
            if (each.actor) {
                renderer->RemoveActor(each.actor);
            }
            each = {};
        }
        if (lines) {
            renderer->RemoveActor(lines);
            lines = nullptr;
        }
    }

    void Build(bool seeThrough) {
        auto& own = faces[seeThrough ? 1 : 0];
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        for (std::size_t i = 0; i < shown.parts->size(); ++i) {
            const auto& part = *(*shown.parts)[i];
            if ((part.opacity < 1.0) != seeThrough) {
                continue;
            }
            const vtkIdType first = points->GetNumberOfPoints();
            for (const auto& point : part.points) {
                points->InsertNextPoint(point.data());
            }
            for (const auto& triangle : part.triangles) {
                cells->InsertNextCell({first + triangle[0], first + triangle[1], first + triangle[2]});
                own.partOf.push_back(i);
            }
        }
        if (own.partOf.empty()) {
            return;
        }
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetPolys(cells);
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        mapper->SetScalarModeToUseCellData();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        own.actor = vtkSmartPointer<vtkActor>::New();
        own.actor->SetMapper(mapper);
        own.actor->GetProperty()->SetInterpolationToFlat();
        own.actor->GetProperty()->SetAmbient(0.35);
        own.actor->GetProperty()->SetDiffuse(0.7);
        if (seeThrough) {
            own.actor->ForceTranslucentOn();
        } else {
            own.actor->ForceOpaqueOn();
        }
        renderer->AddActor(own.actor);
    }

    void BuildLines() {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        std::unordered_map<const ColoredPart*, Edges> kept;
        kept.reserve(shown.parts->size());
        for (const auto& part : *shown.parts) {
            auto known = edges.extract(part.get());
            const auto& own = known ? kept.insert(std::move(known)).position->second : kept.try_emplace(part.get(), EdgesOf(*part)).first->second;
            for (const auto& [from, to] : own) {
                const vtkIdType first = points->InsertNextPoint(from.data());
                cells->InsertNextCell({first, points->InsertNextPoint(to.data())});
            }
        }
        edges = std::move(kept);
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetLines(cells);
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(data);
        lines = vtkSmartPointer<vtkActor>::New();
        lines->SetMapper(mapper);
        lines->PickableOff();
        lines->GetProperty()->SetLighting(false);
        lines->GetProperty()->SetColor(0.16, 0.19, 0.24);
        renderer->AddActor(lines);
    }

    void Color() {
        const std::set<std::string_view> selected(shown.selected.begin(), shown.selected.end());
        std::vector<bool> isSelected(shown.parts ? shown.parts->size() : 0);
        for (std::size_t i = 0; i < isSelected.size(); ++i) {
            isSelected[i] = selected.contains((*shown.parts)[i]->id);
        }
        for (auto& each : faces) {
            if (!each.actor) {
                continue;
            }
            vtkNew<vtkUnsignedCharArray> colors;
            colors->SetNumberOfComponents(4);
            for (const std::size_t i : each.partOf) {
                const auto& part = *(*shown.parts)[i];
                const auto& color = isSelected[i] ? kSelected : part.color;
                const double opacity = isSelected[i] ? std::max(part.opacity, 0.6) : part.opacity;
                const std::array<unsigned char, 4> value{color[0], color[1], color[2], static_cast<unsigned char>(std::lround(255.0 * std::clamp(opacity, 0.0, 1.0)))};
                colors->InsertNextTypedTuple(value.data());
            }
            vtkPolyDataMapper::SafeDownCast(each.actor->GetMapper())->GetInput()->GetCellData()->SetScalars(colors);
        }
    }
};

PartLayer::PartLayer(vtkRenderer* renderer) : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
}

PartLayer::~PartLayer() {
    impl_->Clear();
}

void PartLayer::Set(const ColoredParts& parts) {
    const bool isSame = impl_->shown.parts == parts.parts;
    const auto before = std::exchange(impl_->shown, parts); // Keeps the old parts, so that no new one takes the address of one in `edges`
    if (!isSame) {
        impl_->Clear();
        if (parts.parts && !parts.parts->empty()) {
            impl_->Build(false);
            impl_->Build(true);
            impl_->BuildLines();
            impl_->ApplyCut();
        } else {
            impl_->edges.clear();
        }
    }
    impl_->Color();
}

void PartLayer::SetCut(const Cut& cut) {
    impl_->planes.assign(cut.planes.begin(), cut.planes.end());
    impl_->either = cut.either;
    impl_->ApplyCut();
}

std::string PartLayer::PartAt(double x, double y) const {
    vtkNew<vtkCellPicker> picker;
    picker->SetTolerance(0.0);
    picker->PickFromListOn();
    for (const auto& each : impl_->faces) {
        if (each.actor) {
            picker->AddPickList(each.actor);
        }
    }
    if (picker->GetPickList()->GetNumberOfItems() == 0 || picker->Pick(x, y, 0.0, impl_->renderer) == 0) {
        return {};
    }
    for (const auto& each : impl_->faces) {
        const auto cell = static_cast<std::size_t>(std::max<vtkIdType>(0, picker->GetCellId()));
        if (each.actor && picker->GetActor() == each.actor && cell < each.partOf.size()) {
            return (*impl_->shown.parts)[each.partOf[cell]]->id;
        }
    }
    return {};
}

} // namespace spark3d::viewport
