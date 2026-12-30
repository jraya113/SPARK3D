#include "spark3d/viewport/study_scene.hpp"

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCoordinate.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPolyDataNormals.h>
#include <vtkProperty.h>
#include <vtkProperty2D.h>
#include <vtkRenderer.h>
#include <vtkScalarBarActor.h>
#include <vtkSmartPointer.h>
#include <vtkTextActor.h>
#include <vtkTextProperty.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;

constexpr double kPi = std::numbers::pi;

Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) {
    return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z};
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 Unit(const Vec3& v) {
    const double length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return length > 0.0 ? Vec3{v.x / length, v.y / length, v.z / length} : Vec3{0.0, 0.0, 1.0};
}

/// Two directions at right angles to `v` and to each other.
std::pair<Vec3, Vec3> Across(const Vec3& v) {
    const Vec3 side = Unit(Cross(v, std::abs(v.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}));
    return {side, Cross(v, side)};
}

/// Collects the triangles of all symbols, with one color for each.
class SymbolMesh {
public:
    void SetColor(const std::array<unsigned char, 3>& color) { color_ = color; }

    /// A round tube that changes its radius. A radius of 0 makes a tip.
    void Tube(const Vec3& from, const Vec3& to, double radiusFrom, double radiusTo) {
        const auto [u, v] = Across(Unit(Plus(to, from, -1.0)));
        const auto ring = [&, u = u, v = v](const Vec3& center, double radius) {
            const vtkIdType first = points_->GetNumberOfPoints();
            for (int i = 0; i < kSides; ++i) {
                const double a = 2.0 * kPi * i / kSides;
                const Vec3 p = Plus(Plus(center, u, radius * std::cos(a)), v, radius * std::sin(a));
                points_->InsertNextPoint(p.x, p.y, p.z);
            }
            return first;
        };
        const vtkIdType a = ring(from, radiusFrom);
        const vtkIdType b = ring(to, radiusTo);
        for (int i = 0; i < kSides; ++i) {
            const int next = (i + 1) % kSides;
            Triangle(a + i, a + next, b + next);
            Triangle(a + i, b + next, b + i);
            if (i > 1) {
                Triangle(a, a + i, a + i - 1);
                Triangle(b, b + i - 1, b + i);
            }
        }
    }

    void Ball(const Vec3& center, double radius) {
        constexpr int kRings = 6;
        for (int i = 0; i < kRings; ++i) {
            const double a = kPi * i / kRings;
            const double b = kPi * (i + 1) / kRings;
            Tube(Plus(center, {0, 0, 1}, -radius * std::cos(a)), Plus(center, {0, 0, 1}, -radius * std::cos(b)),
                 radius * std::sin(a), radius * std::sin(b));
        }
    }

    [[nodiscard]] vtkSmartPointer<vtkPolyData> Data() const {
        auto data = vtkSmartPointer<vtkPolyData>::New();
        data->SetPoints(points_);
        data->SetPolys(cells_);
        data->GetCellData()->SetScalars(colors_);
        return data;
    }

    SymbolMesh() { colors_->SetNumberOfComponents(3); }

private:
    static constexpr int kSides = 12;

    void Triangle(vtkIdType a, vtkIdType b, vtkIdType c) {
        const vtkIdType corners[3] = {a, b, c};
        cells_->InsertNextCell(3, corners);
        colors_->InsertNextTypedTuple(color_.data());
    }

    vtkNew<vtkPoints> points_;
    vtkNew<vtkCellArray> cells_;
    vtkNew<vtkUnsignedCharArray> colors_;
    std::array<unsigned char, 3> color_{};
};

void AddSymbol(SymbolMesh& mesh, const StudySymbol& symbol, double size) {
    const double length = size * symbol.size;
    const Vec3 along = Unit(symbol.along);
    mesh.SetColor(symbol.color);
    switch (symbol.shape) {
    case StudySymbol::Shape::Arrow: {
        const Vec3 tail = symbol.away ? symbol.at : Plus(symbol.at, along, -length);
        const Vec3 neck = Plus(tail, along, 0.65 * length);
        mesh.Tube(tail, neck, 0.035 * length, 0.035 * length);
        mesh.Tube(neck, Plus(tail, along, length), 0.11 * length, 0.0);
        break;
    }
    case StudySymbol::Shape::Turn: {
        const auto [u, v] = Across(along);
        const auto at = [&, u = u, v = v](double angle) {
            return Plus(Plus(symbol.at, u, 0.6 * length * std::cos(angle)), v, 0.6 * length * std::sin(angle));
        };
        constexpr int kSteps = 20;
        constexpr double kSweep = 1.5 * kPi;
        for (int i = 0; i < kSteps; ++i) {
            mesh.Tube(at(kSweep * i / kSteps), at(kSweep * (i + 1) / kSteps), 0.035 * length, 0.035 * length);
        }
        const Vec3 forward = Unit(Plus(at(kSweep + 0.01), at(kSweep), -1.0));
        mesh.Tube(at(kSweep), Plus(at(kSweep), forward, 0.35 * length), 0.11 * length, 0.0);
        break;
    }
    case StudySymbol::Shape::Hold: mesh.Tube(Plus(symbol.at, along, 0.4 * length), symbol.at, 0.17 * length, 0.0); break;
    case StudySymbol::Shape::Roll: mesh.Ball(Plus(symbol.at, along, 0.14 * length), 0.14 * length); break;
    case StudySymbol::Shape::Dot: mesh.Ball(symbol.at, 0.1 * length); break;
    }
}

vtkSmartPointer<vtkLookupTable> TableOf(ResultSurface::Colors colors, bool reversed) {
    using Color = std::array<double, 3>;
    constexpr int kSteps = 256;
    auto table = vtkSmartPointer<vtkLookupTable>::New();
    table->SetNumberOfTableValues(kSteps);
    if (colors == ResultSurface::Colors::Rainbow) {
        table->SetHueRange(reversed ? 0.0 : 0.667, reversed ? 0.667 : 0.0);
        table->SetSaturationRange(0.9, 0.9);
        table->SetValueRange(0.95, 0.95);
        table->Build();
        return table;
    }
    static const std::vector<Color> kCoolToWarm{{0.230, 0.299, 0.754}, {0.552, 0.690, 0.996}, {0.865, 0.865, 0.865}, {0.957, 0.598, 0.477}, {0.706, 0.016, 0.150}};
    static const std::vector<Color> kViridis{{0.267, 0.005, 0.329}, {0.283, 0.141, 0.458}, {0.254, 0.265, 0.530}, {0.207, 0.372, 0.553}, {0.164, 0.471, 0.558},
                                             {0.128, 0.567, 0.551}, {0.135, 0.659, 0.518}, {0.267, 0.749, 0.441}, {0.478, 0.821, 0.318}, {0.741, 0.873, 0.150},
                                             {0.993, 0.906, 0.144}};
    const auto& stops = colors == ResultSurface::Colors::CoolToWarm ? kCoolToWarm : kViridis;
    for (int i = 0; i < kSteps; ++i) {
        const double at = static_cast<double>(i) / (kSteps - 1) * static_cast<double>(stops.size() - 1);
        const auto below = std::min(static_cast<std::size_t>(at), stops.size() - 2);
        const double part = at - static_cast<double>(below);
        const auto mix = [&](std::size_t k) { return (1.0 - part) * stops[below][k] + part * stops[below + 1][k]; };
        table->SetTableValue(reversed ? kSteps - 1 - i : i, mix(0), mix(1), mix(2));
    }
    return table;
}

} // namespace

struct StudyScene::Impl {
    vtkSmartPointer<vtkRenderer> renderer;
    vtkNew<vtkPolyData> surface;
    vtkNew<vtkPolyDataNormals> normals;
    vtkNew<vtkPolyDataMapper> mapper;
    vtkNew<vtkActor> actor;
    vtkNew<vtkPolyData> paths;
    vtkNew<vtkPolyDataMapper> pathMapper;
    vtkNew<vtkActor> pathActor;
    vtkNew<vtkPolyData> plain;
    vtkNew<vtkPolyDataMapper> plainMapper;
    vtkNew<vtkActor> plainActor;
    vtkNew<vtkPolyData> flat;
    vtkNew<vtkPolyDataMapper> flatMapper;
    vtkNew<vtkActor> flatActor;
    vtkNew<vtkPolyData> gray;
    vtkNew<vtkPolyDataMapper> grayMapper;
    vtkNew<vtkActor> grayActor;
    vtkNew<vtkScalarBarActor> scale;
    vtkNew<vtkPolyDataMapper> symbolMapper;
    vtkNew<vtkActor> symbols;
    std::vector<vtkSmartPointer<vtkTextActor>> labels;
    std::vector<ResultSurface::Marker> markers;
    std::array<double, 3> textColor{0.1, 0.1, 0.1};
    bool shown = false;

    void SetPoints(const std::vector<Vec3>& points) {
        vtkNew<vtkPoints> data;
        data->SetNumberOfPoints(static_cast<vtkIdType>(points.size()));
        for (std::size_t i = 0; i < points.size(); ++i) {
            data->SetPoint(static_cast<vtkIdType>(i), points[i].x, points[i].y, points[i].z);
        }
        for (vtkPolyData* mesh : {surface.Get(), flat.Get(), gray.Get()}) {
            mesh->SetPoints(data);
            mesh->Modified();
        }
    }

    void PlaceLabels(const std::vector<Vec3>& points) {
        for (std::size_t i = 0; i < labels.size(); ++i) {
            const int point = markers[i].point;
            const Vec3& p = point >= 0 ? points[static_cast<std::size_t>(point)] : markers[i].at;
            labels[i]->GetPositionCoordinate()->SetValue(p.x, p.y, p.z);
        }
    }

    void RemoveLabels() {
        for (const auto& label : labels) {
            renderer->RemoveViewProp(label);
        }
        labels.clear();
        markers.clear();
    }

    void ApplyTextColor() {
        for (auto* text : {scale->GetTitleTextProperty(), scale->GetLabelTextProperty()}) {
            text->SetColor(textColor.data());
        }
        scale->GetFrameProperty()->SetColor(textColor.data());
    }
};

StudyScene::StudyScene(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
    impl_->normals->SetInputData(impl_->surface);
    impl_->normals->SplittingOn();
    impl_->normals->SetFeatureAngle(35.0);
    impl_->normals->ConsistencyOff();
    impl_->mapper->SetInputConnection(impl_->normals->GetOutputPort());
    impl_->mapper->InterpolateScalarsBeforeMappingOn();
    impl_->mapper->ScalarVisibilityOn();
    impl_->actor->SetMapper(impl_->mapper);
    impl_->actor->PickableOff();
    impl_->actor->VisibilityOff();
    impl_->actor->GetProperty()->SetAmbient(0.35); // Dark sides would hide the colors.
    impl_->actor->GetProperty()->SetDiffuse(0.7);
    impl_->actor->GetProperty()->SetEdgeColor(0.2, 0.22, 0.25);
    impl_->actor->GetProperty()->SetLineWidth(0.6F);

    impl_->pathMapper->SetInputData(impl_->paths);
    impl_->pathMapper->InterpolateScalarsBeforeMappingOn();
    impl_->pathMapper->ScalarVisibilityOn();
    impl_->pathActor->SetMapper(impl_->pathMapper);
    impl_->pathActor->PickableOff();
    impl_->pathActor->VisibilityOff();
    impl_->pathActor->GetProperty()->SetLineWidth(2.5F);
    impl_->pathActor->GetProperty()->LightingOff();
    impl_->plainMapper->SetInputData(impl_->plain);
    impl_->plainMapper->ScalarVisibilityOff();
    impl_->plainActor->SetMapper(impl_->plainMapper);
    impl_->plainActor->PickableOff();
    impl_->plainActor->VisibilityOff();
    impl_->plainActor->GetProperty()->SetColor(0.5, 0.53, 0.56);
    impl_->plainActor->GetProperty()->LightingOff();

    impl_->flatMapper->SetInputData(impl_->flat);
    impl_->flatMapper->InterpolateScalarsBeforeMappingOn();
    impl_->flatMapper->ScalarVisibilityOn();
    impl_->flatActor->SetMapper(impl_->flatMapper);
    impl_->flatActor->GetProperty()->LightingOff();
    impl_->flatActor->GetProperty()->SetEdgeColor(0.2, 0.22, 0.25);
    impl_->flatActor->GetProperty()->SetLineWidth(0.6F);
    impl_->grayMapper->SetInputData(impl_->gray);
    impl_->grayMapper->ScalarVisibilityOff();
    impl_->grayActor->SetMapper(impl_->grayMapper);
    impl_->grayActor->GetProperty()->SetInterpolationToFlat();
    impl_->grayActor->GetProperty()->SetColor(0.72, 0.76, 0.81);
    impl_->grayActor->GetProperty()->SetAmbient(0.35);
    impl_->grayActor->GetProperty()->SetDiffuse(0.7);
    for (vtkActor* actor : {impl_->flatActor.Get(), impl_->grayActor.Get()}) {
        actor->PickableOff();
        actor->VisibilityOff();
    }

    auto* scale = impl_->scale.Get();
    scale->SetNumberOfLabels(7);
    scale->SetLabelFormat("%-#.4g");
    scale->SetPosition(0.012, 0.30);
    scale->SetPosition2(0.11, 0.58);
    scale->SetMaximumWidthInPixels(130);
    scale->SetBarRatio(0.22);
    scale->UnconstrainedFontSizeOn();
    for (auto* text : {scale->GetTitleTextProperty(), scale->GetLabelTextProperty()}) {
        text->SetFontSize(13);
        text->BoldOff();
        text->ItalicOff();
        text->ShadowOff();
        text->SetFontFamilyToArial();
    }
    scale->SetVerticalTitleSeparation(10);
    scale->VisibilityOff();

    impl_->symbols->SetMapper(impl_->symbolMapper);
    impl_->symbols->PickableOff();
    impl_->symbols->VisibilityOff();
    impl_->symbols->UseBoundsOff(); // Fitting the view goes by the model.
    impl_->symbols->GetProperty()->SetAmbient(0.35);
    impl_->symbols->GetProperty()->SetDiffuse(0.7);

    renderer->AddActor(impl_->actor);
    renderer->AddActor(impl_->pathActor);
    renderer->AddActor(impl_->plainActor);
    renderer->AddActor(impl_->flatActor);
    renderer->AddActor(impl_->grayActor);
    renderer->AddActor(impl_->symbols);
    renderer->AddViewProp(scale);
    impl_->ApplyTextColor();
}

StudyScene::~StudyScene() {
    ClearResult();
    impl_->renderer->RemoveActor(impl_->actor);
    impl_->renderer->RemoveActor(impl_->pathActor);
    impl_->renderer->RemoveActor(impl_->plainActor);
    impl_->renderer->RemoveActor(impl_->flatActor);
    impl_->renderer->RemoveActor(impl_->grayActor);
    impl_->renderer->RemoveActor(impl_->symbols);
    impl_->renderer->RemoveViewProp(impl_->scale);
}

bool StudyScene::ShowResult(const ResultSurface& surface) {
    ClearResult();
    const int count = static_cast<int>(surface.points.size());
    const auto known = [count](int i) { return i >= 0 && i < count; };
    const auto allKnown = [&](const auto& triangles) {
        return std::all_of(triangles.begin(), triangles.end(), [&](const auto& t) { return known(t[0]) && known(t[1]) && known(t[2]); });
    };
    if ((surface.triangles.empty() && surface.flatTriangles.empty() && surface.lines.empty()) || surface.values.size() != surface.points.size() ||
        !allKnown(surface.triangles) || !allKnown(surface.flatTriangles) || !allKnown(surface.plainTriangles) ||
        !std::all_of(surface.markers.begin(), surface.markers.end(), [&](const auto& m) { return m.point < count; }) ||
        !std::all_of(surface.lines.begin(), surface.lines.end(), [](const auto& l) { return l.points.size() == l.values.size(); })) {
        return false;
    }
    impl_->SetPoints(surface.points);
    const auto fill = [](vtkPolyData* mesh, const std::vector<std::array<int, 3>>& triangles) {
        vtkNew<vtkCellArray> cells;
        for (const auto& t : triangles) {
            const vtkIdType corners[3] = {t[0], t[1], t[2]};
            cells->InsertNextCell(3, corners);
        }
        mesh->SetPolys(cells);
    };
    fill(impl_->surface, surface.triangles);
    fill(impl_->flat, surface.flatTriangles);
    fill(impl_->gray, surface.plainTriangles);
    vtkNew<vtkDoubleArray> values;
    values->SetNumberOfTuples(count);
    for (int i = 0; i < count; ++i) {
        values->SetValue(i, surface.values[static_cast<std::size_t>(i)]);
    }
    impl_->surface->GetPointData()->SetScalars(values);
    impl_->flat->GetPointData()->SetScalars(values);

    if (!surface.lines.empty()) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> lines;
        vtkNew<vtkDoubleArray> along;
        for (const auto& line : surface.lines) {
            lines->InsertNextCell(static_cast<int>(line.points.size()));
            for (std::size_t i = 0; i < line.points.size(); ++i) {
                const Vec3& p = line.points[i];
                lines->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
                along->InsertNextValue(line.values[i]);
            }
        }
        impl_->paths->SetPoints(points);
        impl_->paths->SetLines(lines);
        impl_->paths->GetPointData()->SetScalars(along);
    }

    if (!surface.plainLines.empty()) {
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> lines;
        for (const auto& line : surface.plainLines) {
            lines->InsertNextCell(static_cast<int>(line.size()));
            for (const Vec3& p : line) {
                lines->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
            }
        }
        impl_->plain->SetPoints(points);
        impl_->plain->SetLines(lines);
    }

    // A field with one value everywhere still needs a scale with two ends.
    const double high = surface.high > surface.low ? surface.high
                                                   : surface.low + std::max(1.0e-12, 1.0e-6 * std::abs(surface.low));
    const auto colors = TableOf(surface.colors, surface.lowIsBad);
    colors->SetTableRange(surface.low, high);
    impl_->mapper->SetLookupTable(colors);
    impl_->mapper->SetScalarRange(surface.low, high);
    impl_->flatMapper->SetLookupTable(colors);
    impl_->flatMapper->SetScalarRange(surface.low, high);
    impl_->flatActor->GetProperty()->SetEdgeVisibility(surface.showMesh);
    impl_->grayActor->GetProperty()->SetOpacity(surface.seeThrough ? 0.25 : 1.0);
    impl_->pathMapper->SetLookupTable(colors);
    impl_->pathMapper->SetScalarRange(surface.low, high);
    impl_->scale->SetLookupTable(colors);
    impl_->scale->SetTitle(surface.title.c_str());
    impl_->actor->GetProperty()->SetEdgeVisibility(surface.showMesh);
    impl_->actor->GetProperty()->SetLighting(!surface.isCut);

    impl_->markers = surface.markers;
    for (const auto& marker : surface.markers) {
        auto label = vtkSmartPointer<vtkTextActor>::New();
        label->SetInput(marker.text.c_str());
        // Drawn over the model, which would hide a part of it.
        label->GetPositionCoordinate()->SetCoordinateSystemToWorld();
        label->PickableOff();
        auto* text = label->GetTextProperty();
        text->SetFontFamilyToArial();
        text->SetFontSize(14);
        text->SetColor(0.1, 0.12, 0.15);
        text->SetBackgroundColor(1.0, 1.0, 1.0);
        text->SetBackgroundOpacity(0.85);
        text->FrameOn();
        text->SetFrameColor(0.2, 0.22, 0.25);
        impl_->renderer->AddViewProp(label);
        impl_->labels.push_back(label);
    }
    impl_->PlaceLabels(surface.points);
    impl_->shown = true;
    impl_->actor->SetVisibility(!surface.triangles.empty());
    impl_->flatActor->SetVisibility(!surface.flatTriangles.empty());
    impl_->grayActor->SetVisibility(!surface.plainTriangles.empty());
    impl_->pathActor->SetVisibility(!surface.lines.empty());
    impl_->plainActor->SetVisibility(!surface.plainLines.empty());
    impl_->scale->SetVisibility(!surface.isPlain);
    impl_->mapper->SetScalarVisibility(!surface.isPlain);
    impl_->actor->GetProperty()->SetColor(0.72, 0.76, 0.81); // Only seen without the colors of a result
    return true;
}

void StudyScene::MoveResult(const std::vector<Vec3>& points) {
    if (HasResult() && static_cast<vtkIdType>(points.size()) == impl_->surface->GetNumberOfPoints()) {
        impl_->SetPoints(points);
        impl_->PlaceLabels(points);
    }
}

void StudyScene::ClearResult() {
    impl_->RemoveLabels();
    impl_->shown = false;
    impl_->actor->VisibilityOff();
    impl_->pathActor->VisibilityOff();
    impl_->plainActor->VisibilityOff();
    impl_->flatActor->VisibilityOff();
    impl_->grayActor->VisibilityOff();
    impl_->scale->VisibilityOff();
    impl_->flat->Initialize();
    impl_->gray->Initialize();
    impl_->surface->Initialize();
    impl_->paths->Initialize();
    impl_->plain->Initialize();
}

bool StudyScene::HasResult() const noexcept {
    return impl_->shown;
}

void StudyScene::ShowSymbols(const std::vector<StudySymbol>& symbols, double size) {
    SymbolMesh mesh;
    for (const auto& symbol : symbols) {
        AddSymbol(mesh, symbol, size);
    }
    impl_->symbolMapper->SetInputData(mesh.Data());
    impl_->symbols->SetVisibility(!symbols.empty());
}

void StudyScene::SetScalePlace(double left, double width) {
    impl_->scale->SetPosition(left, impl_->scale->GetPosition()[1]);
    impl_->scale->SetPosition2(width, impl_->scale->GetPosition2()[1]);
}

void StudyScene::SetTextColor(double r, double g, double b) {
    impl_->textColor = {r, g, b};
    impl_->ApplyTextColor();
}

} // namespace spark3d::viewport
