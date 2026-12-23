#include "line_layer.hpp"

#include "overlay_prop.hpp"

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkIdList.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkOpenGLRenderer.h>
#include <vtkOpenGLState.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;
using Lines = std::vector<std::vector<Vec3>>;

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}

/// Gives points at the same place the same number.
class Welder {
public:
    explicit Welder(double tolerance)
        : step_(tolerance) {}
    std::size_t Add(const Vec3& p, std::vector<Vec3>& points) {
        const std::array<long long, 3> key{std::llround(p.x / step_), std::llround(p.y / step_), std::llround(p.z / step_)};
        const auto [it, isNew] = numbers_.try_emplace(key, points.size());
        if (isNew) {
            points.push_back(p);
        }
        return it->second;
    }

private:
    struct Hash {
        std::size_t operator()(const std::array<long long, 3>& key) const noexcept {
            std::size_t sum = 0;
            for (const long long part : key) {
                sum = sum * 1000003U ^ std::hash<long long>{}(part);
            }
            return sum;
        }
    };
    double step_;
    std::unordered_map<std::array<long long, 3>, std::size_t, Hash> numbers_;
};

/// Joins pieces that meet end to end, so that dashes run on from one to the next.
Lines Joined(const std::vector<std::array<std::size_t, 2>>& pieces, const std::vector<Vec3>& points) {
    std::unordered_map<std::size_t, std::vector<std::size_t>> at;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        at[pieces[i][0]].push_back(i);
        at[pieces[i][1]].push_back(i);
    }
    std::vector<bool> used(pieces.size(), false);
    Lines lines;
    const auto walk = [&](std::size_t start, std::size_t first) {
        std::vector<Vec3> line{points[start]};
        std::size_t here = start;
        std::size_t piece = first;
        while (true) {
            used[piece] = true;
            here = pieces[piece][0] == here ? pieces[piece][1] : pieces[piece][0];
            line.push_back(points[here]);
            const auto& next = at[here];
            const auto free = std::find_if(next.begin(), next.end(), [&](std::size_t i) { return !used[i]; });
            if (free == next.end()) {
                break;
            }
            piece = *free;
        }
        lines.push_back(std::move(line));
    };
    // First the lines with loose ends, then the closed ones.
    for (const bool loose : {true, false}) {
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            for (const std::size_t end : pieces[i]) {
                if (!used[i] && (!loose || at[end].size() == 1)) {
                    walk(end, i);
                }
            }
        }
    }
    return lines;
}

vtkSmartPointer<vtkPolyData> DataOf(const Lines& lines) {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    for (const auto& line : lines) {
        cells->InsertNextCell(static_cast<int>(line.size()));
        for (const auto& p : line) {
            cells->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
        }
    }
    auto data = vtkSmartPointer<vtkPolyData>::New();
    data->SetPoints(points);
    data->SetLines(cells);
    return data;
}

} // namespace

BodyLines::BodyLines(vtkPolyData* edges, vtkPolyData* faces, bool isMesh) {
    const double size = std::max({edges ? edges->GetLength() : 0.0, faces ? faces->GetLength() : 0.0, 1.0e-6});
    Welder welder(1.0e-6 * size);
    using Pair = std::array<std::size_t, 2>;
    const auto pairOf = [](std::size_t a, std::size_t b) { return Pair{std::min(a, b), std::max(a, b)}; };
    std::set<Pair> sharp;
    vtkNew<vtkIdList> ids;
    if (edges && !isMesh) {
        auto* cells = edges->GetLines();
        for (cells->InitTraversal(); cells->GetNextCell(ids) != 0;) {
            std::vector<Vec3> line;
            std::size_t last = 0;
            for (vtkIdType i = 0; i < ids->GetNumberOfIds(); ++i) {
                std::array<double, 3> p{};
                edges->GetPoint(ids->GetId(i), p.data());
                line.push_back({p[0], p[1], p[2]});
                const std::size_t number = welder.Add(line.back(), points_);
                if (i > 0) {
                    sharp.insert(pairOf(last, number));
                }
                last = number;
            }
            if (line.size() > 1) {
                edges_.push_back(std::move(line));
            }
        }
    }
    if (!faces) {
        return;
    }
    std::map<Pair, std::vector<Vec3>> sides; // The normals of the triangles beside each line
    auto* cells = faces->GetPolys();
    for (cells->InitTraversal(); cells->GetNextCell(ids) != 0;) {
        if (ids->GetNumberOfIds() != 3) {
            continue;
        }
        std::array<Vec3, 3> corners{};
        std::array<std::size_t, 3> numbers{};
        for (std::size_t i = 0; i < 3; ++i) {
            std::array<double, 3> p{};
            faces->GetPoint(ids->GetId(static_cast<vtkIdType>(i)), p.data());
            corners[i] = {p[0], p[1], p[2]};
            numbers[i] = welder.Add(corners[i], points_);
        }
        Vec3 normal = Cross(Minus(corners[1], corners[0]), Minus(corners[2], corners[0]));
        const double length = Length(normal);
        if (length <= 0.0) {
            continue;
        }
        normal = {normal.x / length, normal.y / length, normal.z / length};
        for (std::size_t i = 0; i < 3; ++i) {
            sides[pairOf(numbers[i], numbers[(i + 1) % 3])].push_back(normal);
        }
    }
    constexpr double kFlat = 1.0 - 1.0e-9;
    const double crease = isMesh ? std::cos(vtkMath::RadiansFromDegrees(30.0)) : -1.0;
    std::vector<Pair> creases;
    for (const auto& [pair, normals] : sides) {
        if (isMesh && (normals.size() != 2 || Dot(normals[0], normals[1]) < crease)) {
            creases.push_back(pair);
        } else if (normals.size() == 2 && Dot(normals[0], normals[1]) < kFlat && !sharp.contains(pair)) {
            folds_.push_back({pair, {normals[0], normals[1]}});
        }
    }
    if (isMesh) {
        edges_ = Joined(creases, points_);
    }
}

Lines BodyLines::Outlines(const Vec3& eye, bool isDirection) const {
    std::vector<std::array<std::size_t, 2>> found;
    for (const auto& fold : folds_) {
        const Vec3 way = isDirection ? eye : Minus(eye, points_[fold.ends[0]]);
        if ((Dot(way, fold.normals[0]) > 0.0) != (Dot(way, fold.normals[1]) > 0.0)) {
            found.push_back(fold.ends);
        }
    }
    return Joined(found, points_);
}

Lines Dashed(const Lines& lines, double length) {
    const double gap = length * 2.0 / 3.0;
    Lines dashes;
    for (const auto& line : lines) {
        bool isOn = true;
        double left = length;
        std::vector<Vec3> dash;
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            const Vec3 way = Minus(line[i + 1], line[i]);
            const double whole = Length(way);
            const auto at = [&](double t) { return Vec3{line[i].x + way.x * t, line[i].y + way.y * t, line[i].z + way.z * t}; };
            double done = 0.0;
            if (isOn && dash.empty()) {
                dash.push_back(line[i]);
            }
            while (whole - done > left) {
                done += left;
                if (isOn) {
                    dash.push_back(at(done / whole));
                    dashes.push_back(std::exchange(dash, {}));
                } else {
                    dash = {at(done / whole)};
                }
                isOn = !isOn;
                left = isOn ? length : gap;
            }
            left -= whole - done;
            if (isOn) {
                dash.push_back(line[i + 1]);
            }
        }
        if (isOn && dash.size() > 1) {
            dashes.push_back(std::move(dash));
        }
    }
    return dashes;
}

struct LineLayer::Impl {
    struct Shown {
        Body body;
        std::array<vtkSmartPointer<vtkActor>, 2> visible; // The edges and the outlines
        std::array<vtkSmartPointer<vtkActor>, 2> hidden;
    };
    vtkRenderer* renderer = nullptr;
    vtkNew<OverlayProp> prop;
    std::vector<Shown> bodies;
    StyleParts style;
    Cut cut;
    bool changed = false;
    std::array<double, 4> lastEye{};
    double lastDash = 0.0;

    vtkSmartPointer<vtkActor> MakeActor(float width) const {
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->ScalarVisibilityOff();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        mapper->SetRelativeCoincidentTopologyLineOffsetParameters(-2.0, -2.0);
        auto actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        actor->GetProperty()->SetLighting(false);
        actor->GetProperty()->SetLineWidth(width);
        CutActor(actor, cut);
        return actor;
    }

    /// Dark lines on a light background, and light ones on a dark one.
    [[nodiscard]] std::array<double, 3> InkColor() const {
        if (style.paper) {
            return {0.20, 0.20, 0.23};
        }
        if (style.faces == FaceLook::None) {
            std::array<double, 3> low{};
            std::array<double, 3> high{};
            renderer->GetBackground(low.data());
            renderer->GetBackground2(high.data());
            if (!renderer->GetGradientBackground()) {
                high = low;
            }
            if ((low[0] + low[1] + low[2] + high[0] + high[1] + high[2]) / 6.0 < 0.45) {
                return {0.84, 0.88, 0.93};
            }
        }
        return {0.12, 0.16, 0.22};
    }

    void Draw(vtkViewport* view) const {
        if (bodies.empty()) {
            return;
        }
        auto* gl = vtkOpenGLRenderer::SafeDownCast(view);
        vtkOpenGLState* state = gl ? gl->GetState() : nullptr;
        if (!state) {
            return;
        }
        constexpr unsigned int kLessOrEqual = 0x0203;
        constexpr unsigned int kGreater = 0x0204;
        const auto drawLines = [view](vtkActor* actor) {
            actor->RenderOpaqueGeometry(view);
            actor->RenderTranslucentPolygonalGeometry(view);
        };
        constexpr unsigned int kDepthTest = 0x0B71;
        state->vtkglEnable(kDepthTest);
        if (style.faces == FaceLook::None) {
            vtkOpenGLState::ScopedglColorMask mask(state);
            state->vtkglColorMask(0, 0, 0, 0);
            for (const auto& body : bodies) {
                if (body.body.covers) {
                    body.body.faces->DrawDepth(view);
                }
            }
        }
        if (style.hidden != HiddenLines::None) {
            state->vtkglDepthFunc(kGreater);
            for (const auto& body : bodies) {
                drawLines(body.hidden[0]);
                drawLines(body.hidden[1]);
            }
            state->vtkglDepthFunc(kLessOrEqual);
        }
        for (const auto& body : bodies) {
            drawLines(body.visible[0]);
            drawLines(body.visible[1]);
        }
    }
};

LineLayer::LineLayer(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
    impl_->prop->PickableOff();
    impl_->prop->UseBoundsOff();
    impl_->prop->VisibilityOff();
    impl_->prop->draw = [impl = impl_.get()](vtkViewport* view) { impl->Draw(view); };
    renderer->AddViewProp(impl_->prop);
}

LineLayer::~LineLayer() {
    impl_->prop->draw = nullptr;
}

void LineLayer::Set(std::vector<Body> bodies, const StyleParts& style) {
    impl_->style = style;
    impl_->bodies.clear();
    if (style.outlines) {
        const bool drawing = style.paper || style.faces == FaceLook::Technical;
        const float width = drawing ? 1.8F : 1.25F;
        const float behind = style.hidden == HiddenLines::Solid ? width : 1.0F;
        for (auto& body : bodies) {
            impl_->bodies.push_back({std::move(body), {impl_->MakeActor(width), impl_->MakeActor(width)},
                                     {impl_->MakeActor(behind), impl_->MakeActor(behind)}});
        }
    }
    impl_->prop->SetVisibility(impl_->bodies.empty() ? 0 : 1);
    impl_->changed = true;
}

void LineLayer::SetCut(const Cut& cut) {
    impl_->cut = cut;
    for (const auto& body : impl_->bodies) {
        for (const auto& actor : {body.visible[0], body.visible[1], body.hidden[0], body.hidden[1]}) {
            CutActor(actor, cut);
        }
    }
}

void LineLayer::BeforeRender() {
    vtkCamera* camera = impl_->renderer->GetActiveCamera();
    const int height = impl_->renderer->GetSize()[1];
    if (impl_->bodies.empty() || !camera || height <= 0) {
        return;
    }
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    camera->GetPosition(eye.data());
    camera->GetDirectionOfProjection(forward.data());
    const bool isParallel = camera->GetParallelProjection() != 0;
    // The dashes keep about the same length on the screen. They change in steps, so that they don't
    // creep along the lines while the user zooms.
    const double visible = isParallel ? 2.0 * camera->GetParallelScale()
                                      : 2.0 * camera->GetDistance() * std::tan(vtkMath::RadiansFromDegrees(camera->GetViewAngle()) / 2.0);
    const double dash = std::exp2(std::round(2.0 * std::log2(std::max(7.0 * visible / height, 1.0e-9))) / 2.0);
    const auto& seenFrom = isParallel ? forward : eye;
    const std::array<double, 4> now{seenFrom[0], seenFrom[1], seenFrom[2], isParallel ? 1.0 : 0.0};
    const bool moved = now != impl_->lastEye;
    if (impl_->changed || moved || dash != impl_->lastDash) {
        for (const auto& shown : impl_->bodies) {
            vtkMatrix4x4* place = shown.body.faces->GetUserMatrix();
            std::array<double, 4> from{now[0], now[1], now[2], isParallel ? 0.0 : 1.0};
            if (place) {
                vtkNew<vtkMatrix4x4> back;
                vtkMatrix4x4::Invert(place, back);
                back->MultiplyPoint(from.data(), from.data());
            }
            const auto show = [&](std::size_t kind, const Lines& lines) {
                static_cast<vtkPolyDataMapper*>(shown.visible[kind]->GetMapper())->SetInputData(DataOf(lines));
                if (impl_->style.hidden != HiddenLines::None) {
                    static_cast<vtkPolyDataMapper*>(shown.hidden[kind]->GetMapper())
                        ->SetInputData(DataOf(impl_->style.hidden == HiddenLines::Dashed ? Dashed(lines, dash) : lines));
                }
            };
            if (impl_->changed || dash != impl_->lastDash) {
                show(0, shown.body.lines->Edges());
            }
            show(1, shown.body.lines->Outlines({from[0], from[1], from[2]}, isParallel));
        }
        impl_->lastEye = now;
        impl_->lastDash = dash;
        impl_->changed = false;
    }
    const auto ink = impl_->InkColor();
    for (const auto& shown : impl_->bodies) {
        const auto& color = shown.body.color[0] < 0.0 ? ink : shown.body.color;
        for (const auto& actor : {shown.visible[0], shown.visible[1], shown.hidden[0], shown.hidden[1]}) {
            actor->SetUserMatrix(shown.body.faces->GetUserMatrix());
            actor->GetProperty()->SetColor(color[0], color[1], color[2]);
            actor->GetProperty()->SetOpacity(shown.body.opacity);
        }
    }
}

} // namespace spark3d::viewport
