#include "annotation_layer.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkTextActor3D.h>
#include <vtkTextProperty.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::viewport {

using kernel::Vec2;
using kernel::Vec3;

namespace {

constexpr int kFontPixels = 64; // Size of the picture that a text is drawn into

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/// A place on the screen, in framebuffer pixels.
Vec2 OnScreen(vtkRenderer* renderer, const Vec3& p) {
    renderer->SetWorldPoint(p.x, p.y, p.z, 1.0);
    renderer->WorldToDisplay();
    std::array<double, 3> at{};
    renderer->GetDisplayPoint(at.data());
    return {at[0], at[1]};
}

double FromLine(const Vec2& at, const Vec2& a, const Vec2& b) {
    const double du = b.u - a.u;
    const double dv = b.v - a.v;
    const double square = du * du + dv * dv;
    const double t = square > 0.0 ? std::clamp(((at.u - a.u) * du + (at.v - a.v) * dv) / square, 0.0, 1.0) : 0.0;
    return std::hypot(at.u - a.u - t * du, at.v - a.v - t * dv);
}

bool IsInside(const Vec2& at, const std::array<Vec2, 4>& box) {
    bool left = false;
    bool right = false;
    for (std::size_t i = 0; i < box.size(); ++i) {
        const Vec2& a = box[i];
        const Vec2& b = box[(i + 1) % box.size()];
        const double side = (b.u - a.u) * (at.v - a.v) - (b.v - a.v) * (at.u - a.u);
        left = left || side > 0.0;
        right = right || side < 0.0;
    }
    return left != right;
}

vtkSmartPointer<vtkActor> WeldActor(const std::vector<kernel::Shape>& beads) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> triangles;
    for (const auto& bead : beads) {
        const TopoDS_Shape& shape = kernel::OcctShape(bead);
        const BRepMesh_IncrementalMesh mesher(shape, 0.02, true, 0.2);
        for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
            TopLoc_Location place;
            const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), place);
            if (mesh.IsNull()) {
                continue;
            }
            const vtkIdType first = points->GetNumberOfPoints();
            for (int i = 1; i <= mesh->NbNodes(); ++i) {
                const gp_Pnt p = mesh->Node(i).Transformed(place.Transformation());
                points->InsertNextPoint(p.X(), p.Y(), p.Z());
            }
            for (int i = 1; i <= mesh->NbTriangles(); ++i) {
                int a = 0;
                int b = 0;
                int c = 0;
                mesh->Triangle(i).Get(a, b, c);
                triangles->InsertNextCell({first + a - 1, first + b - 1, first + c - 1});
            }
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetPolys(triangles);
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->GetProperty()->SetInterpolationToFlat();
    actor->GetProperty()->SetAmbient(0.3);
    actor->GetProperty()->SetDiffuse(0.7);
    return actor;
}

} // namespace

AnnotationLayer::AnnotationLayer(vtkRenderer* renderer)
    : renderer_(renderer) {}

AnnotationLayer::~AnnotationLayer() {
    Set({});
}

void AnnotationLayer::Set(const std::vector<drawing::ModelAnnotation>& annotations) {
    for (const auto& item : items_) {
        Remove(item);
    }
    items_.clear();
    for (const auto& annotation : annotations) {
        Build(annotation);
    }
}

void AnnotationLayer::Remove(const Item& item) {
    renderer_->RemoveActor(item.actor);
    renderer_->RemoveActor(item.weld);
    for (const auto& text : item.texts) {
        renderer_->RemoveActor(text);
    }
}

drawing::Frame AnnotationLayer::FrameNow(const drawing::ModelAnnotation& annotation, const drawing::Frame& before) const {
    auto* camera = renderer_->GetActiveCamera();
    std::array<double, 3> look{};
    std::array<double, 3> up{};
    camera->GetDirectionOfProjection(look.data());
    camera->GetViewUp(up.data());
    return drawing::ReadableFrame(annotation.frame, {-look[0], -look[1], -look[2]}, {up[0], up[1], up[2]}, before);
}

void AnnotationLayer::FaceCamera() {
    for (auto& item : items_) {
        const auto frame = FrameNow(item.annotation, item.frame);
        if (Dot(frame.right, item.frame.right) > 0.0 && Dot(frame.up, item.frame.up) > 0.0) {
            continue;
        }
        Remove(item);
        Item turned;
        turned.annotation = std::move(item.annotation);
        turned.frame = frame;
        Draw(turned);
        item = std::move(turned);
    }
}

void AnnotationLayer::Build(const drawing::ModelAnnotation& annotation) {
    if (annotation.isListedOnly) {
        return;
    }
    Item item;
    item.annotation = annotation;
    item.frame = FrameNow(annotation, annotation.frame);
    Draw(item);
    items_.push_back(std::move(item));
}

void AnnotationLayer::Draw(Item& item) {
    auto annotation = item.annotation;
    annotation.frame = item.frame;
    const auto graphics = drawing::DrawAnnotation(annotation);
    const auto& [right, up] = annotation.frame;
    const Vec3 toward = drawing::TowardViewer(annotation.frame);
    const double unit = annotation.textHeight / drawing::kTextHeight;
    const double depth = Dot(annotation.at, toward);
    const auto place = [&](const Vec2& p) {
        return Vec3{(p.u * right.x + p.v * up.x) * unit + depth * toward.x, (p.u * right.y + p.v * up.y) * unit + depth * toward.y,
                    (p.u * right.z + p.v * up.z) * unit + depth * toward.z};
    };
    item.id = annotation.id;
    item.isWeld = annotation.weld.has_value();
    item.at = annotation.at;
    item.normal = toward;

    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkCellArray> shapes;
    const auto addPoint = [&](const Vec2& p) {
        const Vec3 at = place(p);
        return points->InsertNextPoint(at.x, at.y, at.z);
    };
    for (const auto& stroke : graphics.strokes) {
        for (std::size_t i = 0; i + 1 < stroke.curve.points.size(); ++i) {
            const Vec2& from = stroke.curve.points[i];
            const Vec2& to = stroke.curve.points[i + 1];
            item.lines.emplace_back(place(from), place(to));
            // The only dashed line is that of an ISO weld symbol.
            const double length = std::hypot(to.u - from.u, to.v - from.v);
            const int dashes = stroke.pen == drawing::Pen::Hidden ? std::max(1, static_cast<int>(std::lround(length / 2.4))) : 1;
            const double share = dashes > 1 ? 0.6 : 1.0;
            for (int dash = 0; dash < dashes; ++dash) {
                const auto at = [&](double t) { return Vec2{from.u + t * (to.u - from.u), from.v + t * (to.v - from.v)}; };
                lines->InsertNextCell(2);
                lines->InsertCellPoint(addPoint(at(static_cast<double>(dash) / dashes)));
                lines->InsertCellPoint(addPoint(at((dash + share) / dashes)));
            }
        }
    }
    for (const auto& fill : graphics.fills) {
        shapes->InsertNextCell(static_cast<int>(fill.points.size()));
        for (const auto& p : fill.points) {
            shapes->InsertCellPoint(addPoint(p));
        }
    }
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    data->SetLines(lines);
    data->SetPolys(shapes);
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    // Lines that lie in a face stay visible on it.
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyLineOffsetParameters(0.0, -8.0);
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -8.0);
    item.actor = vtkSmartPointer<vtkActor>::New();
    item.actor->SetMapper(mapper);
    item.actor->PickableOff();
    item.actor->GetProperty()->LightingOff();
    item.actor->GetProperty()->SetLineWidth(1.6F);
    renderer_->AddActor(item.actor);

    for (const auto& label : graphics.labels) {
        const double width = drawing::TextWidth(label.text, label.height, label.bold);
        const Vec2 along{std::cos(label.angle), std::sin(label.angle)};
        const double back = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? 0.5 * width
                                                                                                              : width;
        const Vec2 start{label.at.u - back * along.u, label.at.v - back * along.v};
        const auto corner = [&](double u, double v) {
            return place({start.u + u * along.u - v * along.v, start.v + u * along.v + v * along.u});
        };
        item.boxes.push_back({corner(0.0, -0.5), corner(width, -0.5), corner(width, label.height + 0.5), corner(0.0, label.height + 0.5)});

        const auto text = vtkSmartPointer<vtkTextActor3D>::New();
        text->SetInput(label.text.c_str());
        text->PickableOff();
        auto* style = text->GetTextProperty();
        style->SetFontFamilyToArial();
        style->SetFontSize(kFontPixels);
        style->SetBold(label.bold ? 1 : 0);
        style->SetJustificationToLeft();
        style->SetVerticalJustificationToBottom();
        style->UseTightBoundingBoxOff();
        std::array<int, 4> box{}; // Of the picture, whose origin is on the base line
        text->GetBoundingBox(box.data());
        // VTK's own font is not as wide as the one that the drawing was laid out for.
        const double scale = drawing::FontSize(label.height) * unit / kFontPixels;
        const double inPixels = std::max(1, box[1] - box[0]);
        const double stretch = std::clamp(width * unit / (scale * inPixels), 0.8, 1.25);
        const Vec3 origin = place(start);
        const auto way = [&](double u, double v) {
            return Vec3{u * right.x + v * up.x, u * right.y + v * up.y, u * right.z + v * up.z};
        };
        const Vec3 x = way(along.u, along.v);
        const Vec3 y = way(-along.v, along.u);
        vtkNew<vtkMatrix4x4> matrix;
        const std::array<std::array<double, 4>, 3> rows{{{x.x, y.x, toward.x, origin.x}, {x.y, y.y, toward.y, origin.y}, {x.z, y.z, toward.z, origin.z}}};
        for (int row = 0; row < 3; ++row) {
            const auto& from = rows[static_cast<std::size_t>(row)];
            matrix->SetElement(row, 0, from[0] * scale * stretch);
            matrix->SetElement(row, 1, from[1] * scale);
            matrix->SetElement(row, 2, from[2] * scale);
            matrix->SetElement(row, 3, from[3]);
        }
        text->SetUserMatrix(matrix);
        renderer_->AddActor(text);
        item.texts.push_back(text);
    }
    if (annotation.weld && !annotation.weld->beads.empty()) {
        item.weld = WeldActor(annotation.weld->beads);
        renderer_->AddActor(item.weld);
        CutWeld(item);
    }
    Color(item);
    Show(item);
}

void AnnotationLayer::SetCut(const Cut& cut) {
    cut_ = cut;
    for (const auto& item : items_) {
        CutWeld(item);
    }
}

void AnnotationLayer::CutWeld(const Item& item) const {
    if (item.weld) {
        CutActor(item.weld, cut_);
    }
}

void AnnotationLayer::SetShown(bool others, bool welds) {
    othersShown_ = others;
    weldsShown_ = welds;
    for (const auto& item : items_) {
        Show(item);
    }
}

void AnnotationLayer::Show(const Item& item) const {
    const int shown = (item.isWeld ? weldsShown_ : othersShown_) ? 1 : 0;
    item.actor->SetVisibility(shown);
    if (item.weld) {
        item.weld->SetVisibility(shown);
    }
    for (const auto& text : item.texts) {
        text->SetVisibility(shown);
    }
}

void AnnotationLayer::Color(Item& item) const {
    if (item.weld) {
        const bool isSelected = item.id == selected_ && selected_ != 0;
        item.weld->GetProperty()->SetColor(isSelected ? 0.95 : 0.85, isSelected ? 0.55 : 0.68, isSelected ? 0.15 : 0.36);
    }
    const std::array<double, 3> color = item.id == selected_ && selected_ != 0 ? std::array{0.85, 0.35, 0.0} : std::array{0.05, 0.16, 0.42};
    item.actor->GetProperty()->SetColor(color[0], color[1], color[2]);
    for (const auto& text : item.texts) {
        text->GetTextProperty()->SetColor(color[0], color[1], color[2]);
    }
}

void AnnotationLayer::Select(int id) {
    if (selected_ == id) {
        return;
    }
    selected_ = id;
    for (auto& item : items_) {
        Color(item);
    }
}

AnnotationLayer::Hit AnnotationLayer::Pick(double x, double y, double reach) const {
    const Vec2 at{x, y};
    Hit best;
    double closest = reach;
    for (const auto& item : items_) {
        if (!(item.isWeld ? weldsShown_ : othersShown_)) {
            continue;
        }
        for (const auto& box : item.boxes) {
            std::array<Vec2, 4> corners{};
            std::transform(box.begin(), box.end(), corners.begin(), [this](const Vec3& p) { return OnScreen(renderer_, p); });
            if (IsInside(at, corners)) {
                return {item.id, item.at};
            }
        }
        for (const auto& [from, to] : item.lines) {
            const double distance = FromLine(at, OnScreen(renderer_, from), OnScreen(renderer_, to));
            if (distance < closest) {
                closest = distance;
                best = {item.id, item.at};
            }
        }
    }
    return best;
}

std::optional<Vec3> AnnotationLayer::OnPlane(int id, double x, double y) const {
    const auto item = std::find_if(items_.begin(), items_.end(), [id](const auto& each) { return each.id == id; });
    if (item == items_.end()) {
        return std::nullopt;
    }
    const auto world = [&](double z) {
        renderer_->SetDisplayPoint(x, y, z);
        renderer_->DisplayToWorld();
        std::array<double, 4> p{};
        renderer_->GetWorldPoint(p.data());
        return Vec3{p[0] / p[3], p[1] / p[3], p[2] / p[3]};
    };
    const Vec3 from = world(0.0);
    const Vec3 to = world(1.0);
    const Vec3 ray{to.x - from.x, to.y - from.y, to.z - from.z};
    const double slope = Dot(ray, item->normal);
    if (std::abs(slope) < 1.0e-3 * std::sqrt(Dot(ray, ray))) {
        return std::nullopt; // Seen from its edge
    }
    const double t = Dot({item->at.x - from.x, item->at.y - from.y, item->at.z - from.z}, item->normal) / slope;
    return Vec3{from.x + t * ray.x, from.y + t * ray.y, from.z + t * ray.z};
}

} // namespace spark3d::viewport
