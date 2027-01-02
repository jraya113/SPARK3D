#include "picked_file.hpp"
#include "file_dialogs.hpp"
#include "page_pdf.hpp"
#include "simulation.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/report.hpp"
#include "study_guide.hpp"

#include <QBuffer>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QSlider>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::SurfacePlace;
using kernel::Vec3;
using simulation::LoadDirection;
using simulation::LoadKind;
using simulation::Quantity;
using simulation::StudyKind;
using simulation::SupportKind;
using viewport::StudySymbol;
using Shape = StudySymbol::Shape;

namespace {

using Color = std::array<unsigned char, 3>;
constexpr Color kLoadColor{0xe0, 0x7a, 0x10};
constexpr Color kHeatColor{0xd3, 0x2f, 0x2f};
constexpr Color kColdColor{0x1d, 0x8f, 0xd8};
constexpr Color kSupportColor{0x23, 0x9a, 0x46};
constexpr Color kFlowColor{0x1d, 0x8f, 0xd8};
constexpr int kWalls = 1; // In the list of places where a flow is shown. The cuts follow it.

constexpr double kFramesPerTurn = 50.0;
constexpr int kFramesPerMoment = 2; // Of an impact

Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) {
    return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 Scaled(const Vec3& v, double factor) {
    return {v.x * factor, v.y * factor, v.z * factor};
}

Vec3 Unit(const Vec3& v) {
    const double length = std::sqrt(Dot(v, v));
    return length > 0.0 ? Scaled(v, 1.0 / length) : Vec3{0.0, 0.0, 1.0};
}

/// The middle of the places and the axis that they lie around, or their common direction.
SurfacePlace AxisOf(const std::vector<SurfacePlace>& places) {
    SurfacePlace out;
    for (const auto& p : places) {
        out.at = Plus(out.at, p.at, 1.0 / static_cast<double>(places.size()));
    }
    out.normal = places.front().normal;
    double best = 0.01;
    for (const auto& p : places) {
        const Vec3 axis = Cross(places.front().normal, p.normal);
        if (const double length = std::sqrt(Dot(axis, axis)); length > best) {
            best = length;
            out.normal = Scaled(axis, 1.0 / length);
        }
    }
    if (best > 0.01) { // The solver turns the axis of round faces the same way.
        const Vec3& a = out.normal;
        const double sign = std::abs(a.z) > 0.5 ? a.z : std::abs(a.y) > 0.5 ? a.y : a.x;
        out.normal = Scaled(a, sign < 0.0 ? -1.0 : 1.0);
    }
    return out;
}

} // namespace

QString Simulation::IconOf(SupportKind kind) {
    switch (kind) {
    case SupportKind::Fixed: return QStringLiteral("support-fixed");
    case SupportKind::Frictionless: return QStringLiteral("support-frictionless");
    case SupportKind::Pin: return QStringLiteral("support-pin");
    case SupportKind::Displacement: return QStringLiteral("support-displacement");
    }
    return {};
}

QString Simulation::IconOf(LoadKind kind) {
    switch (kind) {
    case LoadKind::Force: return QStringLiteral("load-force");
    case LoadKind::Pressure: return QStringLiteral("load-pressure");
    case LoadKind::Bearing: return QStringLiteral("load-bearing");
    case LoadKind::Moment: return QStringLiteral("load-moment");
    case LoadKind::Gravity: return QStringLiteral("load-gravity");
    case LoadKind::Spin: return QStringLiteral("load-spin");
    case LoadKind::Warming: return QStringLiteral("load-warming");
    case LoadKind::Temperature: return QStringLiteral("heat-temperature");
    case LoadKind::HeatFlow: return QStringLiteral("heat-flow");
    case LoadKind::Convection: return QStringLiteral("heat-convection");
    case LoadKind::HeatSource: return QStringLiteral("heat-source");
    case LoadKind::HeatSpot: return QStringLiteral("heat-spot");
    case LoadKind::Wind: return QStringLiteral("flow-wind");
    case LoadKind::FlowSpeed: return QStringLiteral("flow-speed");
    case LoadKind::FlowVolume: return QStringLiteral("flow-volume");
    case LoadKind::FlowPressure: return QStringLiteral("flow-pressure");
    case LoadKind::Speed: return QStringLiteral("load-impact");
    case LoadKind::Fan: return QStringLiteral("cooling-fan");
    case LoadKind::Preload: return QStringLiteral("load-preload");
    }
    return {};
}

void Simulation::ShowTab(bool open) {
    if (open_ != open) {
        open_ = open;
        guide_->SetTabOpen(open);
        UpdateGuide();
        UpdateView();
    }
}

void Simulation::UpdateView() {
    if (!studies_ || !workspace_.viewport_) {
        return;
    }
    const auto* solved = CurrentResult();
    const auto* study = editor_.Get().Active();
    bool fits = false; // The bodies still have the shape that was solved
    if (solved && study) {
        fits = ShapesOf(solved->result.study) == solved->shapes;
    }
    const bool results = open_ && fits && show_->isChecked();
    ShowSymbols(open_ && !results ? study : nullptr);
    if (results) {
        ShowResult();
    } else {
        ClearResult();
    }
}

/// The signs of loads and supports in the 3D view
class SymbolDrawing {
public:
    SymbolDrawing(Simulation& workspace, const Simulation::Study* study) : workspace_(workspace), study_(study) {}

    void Run();

private:
    void FindShapes();
    std::vector<kernel::SurfacePlace> PlacesOn(const std::vector<std::string>& ids);
    void Add(Shape kind, const Vec3& at, const Vec3& along, const Color& color, bool away = false, double scale = 1.0);
    void Arrow(const SurfacePlace& p, const Vec3& along, const Color& color);
    void AddLoad(const simulation::Load& load, const std::vector<kernel::SurfacePlace>& places, double sign, const Vec3& middle);
    void AddForce(const std::vector<kernel::SurfacePlace>& places, const simulation::Load& load, double sign);
    void AddHeatSource(const Vec3& middle, const simulation::Load& load);
    void AddHeatSpot(const std::vector<kernel::SurfacePlace>& places, const simulation::Load& load, double sign);
    void AddWind(const simulation::Load& load, const Vec3& middle);
    void AddSpeed(const Vec3& middle, const simulation::Load& load, double sign);
    void AddFan(const simulation::Load& load, double sign);

    Simulation& workspace_;
    const Simulation::Study* study_;
    std::vector<StudySymbol> symbols_;
    double size_ = 10.0;
    std::map<std::string, kernel::Shape> shapes_;
    kernel::BoundingBox b_;
};

void SymbolDrawing::Run() {
    if (!workspace_.workspace_.viewport_) {
        return;
    }
    FindShapes();
    if (!shapes_.empty()) {
        size_ = 0.11 * std::hypot(b_.SizeX(), b_.SizeY(), b_.SizeZ());
        const Vec3 middle{0.5 * (b_.min.x + b_.max.x), 0.5 * (b_.min.y + b_.max.y), 0.5 * (b_.min.z + b_.max.z)};
        for (const auto& support : study_->supports) {
            if (!simulation::Accepts(study_->kind, support.kind)) {
                continue;
            }
            for (const auto& p : PlacesOn(support.faceIds)) {
                const bool rolls = support.kind == SupportKind::Frictionless || support.kind == SupportKind::Pin;
                Add(rolls ? Shape::Roll : Shape::Hold, p.at, p.normal, kSupportColor, false, 0.8);
            }
        }
        for (const auto& load : study_->loads) {
            if (!simulation::Accepts(study_->kind, load.kind)) {
                continue;
            }
            const auto places = PlacesOn(load.faceIds);
            if (simulation::NeedsFaces(load.kind) && places.empty()) {
                continue;
            }
            const double sign = load.magnitude < 0.0 ? -1.0 : 1.0;
            AddLoad(load, places, sign, middle);
        }
    }
    workspace_.workspace_.viewport_->ShowSymbols(symbols_, size_);
}

void SymbolDrawing::FindShapes() {
    if (study_) {
        for (const auto& id : simulation::BodiesOf(*study_)) {
            const auto shape = workspace_.ShapeOfPart(*study_, id);
            const auto box = shape ? kernel::KernelAdapter::ComputeBoundingBox(shape.value) : kernel::Result<kernel::BoundingBox>::Failure({});
            if (!box) {
                continue; // Its rows in the browser say so.
            }
            const auto& own = box.value;
            b_ = shapes_.empty() ? own
                                 : kernel::BoundingBox{{std::min(b_.min.x, own.min.x), std::min(b_.min.y, own.min.y), std::min(b_.min.z, own.min.z)},
                                                       {std::max(b_.max.x, own.max.x), std::max(b_.max.y, own.max.y), std::max(b_.max.z, own.max.z)}};
            shapes_.emplace(id, shape.value);
        }
    }
}

std::vector<kernel::SurfacePlace> SymbolDrawing::PlacesOn(const std::vector<std::string>& ids) {
    std::vector<SurfacePlace> out;
    const int rows = ids.size() > 3 ? 2 : 3;
    for (const auto& id : ids) {
        const auto shape = shapes_.find(simulation::BodyAndFace(*study_, id).bodyId);
        if (const auto index = workspace_.FaceIndex(*study_, id); index && shape != shapes_.end()) {
            const auto places = kernel::KernelAdapter::SampleFace(shape->second, *index, rows);
            out.insert(out.end(), places.begin(), places.end());
        }
    }
    return out;
}

void SymbolDrawing::Add(Shape kind, const Vec3& at, const Vec3& along, const Color& color, bool away, double scale) {
    symbols_.push_back({kind, at, along, away, color, scale});
}

void SymbolDrawing::Arrow(const SurfacePlace& p, const Vec3& along, const Color& color) {
    Add(Shape::Arrow, p.at, along, color, Dot(along, p.normal) > 0.0);
}

void SymbolDrawing::AddLoad(const simulation::Load& load, const std::vector<kernel::SurfacePlace>& places, double sign, const Vec3& middle) {
    switch (load.kind) {
    case LoadKind::Force: {
        AddForce(places, load, sign);
        break;
    }
    case LoadKind::Pressure:
        for (const auto& p : places) {
            Arrow(p, Scaled(p.normal, -sign), kLoadColor);
        }
        break;
    case LoadKind::Bearing: {
        const Vec3 along = Scaled(Unit(load.direction), sign);
        for (const auto& p : places) {
            if (Dot(p.normal, along) < -0.3) {
                Arrow(p, along, kLoadColor);
            }
        }
        break;
    }
    case LoadKind::Moment:
    case LoadKind::Spin: {
        const auto axis = AxisOf(places);
        Add(Shape::Turn, axis.at, Scaled(Unit(load.along == LoadDirection::Vector ? load.direction : axis.normal), sign), kLoadColor, false, 1.6);
        break;
    }
    case LoadKind::Preload: { // Both ends of the bolt are pulled together.
        const auto axis = AxisOf(places);
        Add(Shape::Arrow, Plus(axis.at, axis.normal, 1.2 * size_), Scaled(axis.normal, -1.0), kLoadColor);
        Add(Shape::Arrow, Plus(axis.at, axis.normal, -1.2 * size_), axis.normal, kLoadColor);
        break;
    }
    case LoadKind::Gravity:
        Add(Shape::Arrow, {middle.x, middle.y, b_.max.z + 1.7 * size_}, Scaled(Unit(load.direction), sign), kLoadColor, false, 1.6);
        break;
    case LoadKind::Warming: Add(Shape::Dot, middle, {0, 0, 1}, sign > 0.0 ? kHeatColor : kColdColor, false, 2.0); break;
    case LoadKind::HeatSource: {
        AddHeatSource(middle, load);
        break;
    }
    case LoadKind::HeatSpot: {
        AddHeatSpot(places, load, sign);
        break;
    }
    case LoadKind::Temperature:
        for (const auto& p : places) {
            Add(Shape::Dot, p.at, p.normal, load.magnitude > study_->freeTemperature ? kHeatColor : kColdColor);
        }
        break;
    case LoadKind::HeatFlow:
        for (const auto& p : places) {
            Arrow(p, Scaled(p.normal, -sign), kHeatColor);
        }
        break;
    case LoadKind::Convection:
        for (const auto& p : places) {
            Arrow(p, p.normal, kColdColor);
        }
        break;
    case LoadKind::Wind: {
        AddWind(load, middle);
        break;
    }
    case LoadKind::Speed: {
        AddSpeed(middle, load, sign);
        break;
    }
    case LoadKind::Fan: {
        AddFan(load, sign);
        break;
    }
    case LoadKind::FlowSpeed:
    case LoadKind::FlowVolume:
        for (const auto& p : places) {
            Arrow(p, Scaled(p.normal, -sign), kFlowColor);
        }
        break;
    case LoadKind::FlowPressure:
        for (const auto& p : places) {
            Add(Shape::Dot, p.at, p.normal, kFlowColor);
        }
        break;
    }
}

void SymbolDrawing::AddForce(const std::vector<kernel::SurfacePlace>& places, const simulation::Load& load, double sign) {
    Vec3 inward;
    for (const auto& p : places) {
        inward = Plus(inward, p.normal, -1.0);
    }
    const Vec3 along = Scaled(Unit(load.along == LoadDirection::Vector ? load.direction : inward), sign);
    for (const auto& p : places) {
        Arrow(p, along, kLoadColor);
    }
}

void SymbolDrawing::AddHeatSource(const Vec3& middle, const simulation::Load& load) {
    Vec3 at = middle;
    if (const auto shape = shapes_.find(load.bodyId); shape != shapes_.end()) {
        if (const auto box = kernel::KernelAdapter::ComputeBoundingBox(shape->second)) {
            at = Scaled(Plus(box.value.min, box.value.max), 0.5);
        }
    }
    Add(Shape::Dot, at, {0, 0, 1}, kHeatColor, false, 2.0);
}

void SymbolDrawing::AddHeatSpot(const std::vector<kernel::SurfacePlace>& places, const simulation::Load& load, double sign) {
    // A ball of the size of the spot
    const auto nearest = std::ranges::min_element(places, {}, [&load](const SurfacePlace& p) {
        return std::hypot(p.at.x - load.at.x, p.at.y - load.at.y, p.at.z - load.at.z);
    });
    Add(Shape::Dot, load.at, nearest->normal, sign > 0.0 ? kHeatColor : kColdColor, false, std::clamp(5.0 * load.diameter / size_, 0.3, 3.0));
}

void SymbolDrawing::AddWind(const simulation::Load& load, const Vec3& middle) {
    // A row of arrows in front of the body
    const Vec3 along = Unit(load.direction);
    const Vec3 side = Unit(Cross(along, std::abs(along.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}));
    const double reach = 0.5 * (std::abs(along.x) * b_.SizeX() + std::abs(along.y) * b_.SizeY() + std::abs(along.z) * b_.SizeZ()) + size_;
    for (const double place : {-1.2, 0.0, 1.2}) {
        Add(Shape::Arrow, Plus(Plus(middle, along, -reach), side, place * size_), along, kFlowColor, false, 1.6);
    }
}

void SymbolDrawing::AddSpeed(const Vec3& middle, const simulation::Load& load, double sign) {
    Vec3 at{middle.x, middle.y, middle.z};
    double reach = 0.5 * std::hypot(b_.SizeX(), b_.SizeY(), b_.SizeZ());
    if (const auto shape = shapes_.find(load.bodyId); shape != shapes_.end()) {
        if (const auto box = kernel::KernelAdapter::ComputeBoundingBox(shape->second)) {
            at = Scaled(Plus(box.value.min, box.value.max), 0.5);
            reach = 0.5 * std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ());
        }
    }
    const Vec3 along = Scaled(Unit(load.direction), sign);
    Add(Shape::Arrow, Plus(at, along, -reach), along, kLoadColor, false, 1.6);
}

void SymbolDrawing::AddFan(const simulation::Load& load, double sign) {
    // A turning arrow in the opening, and the way of the air through it
    const Vec3 along = Scaled(Unit(load.direction), sign);
    Add(Shape::Turn, load.at, along, kFlowColor, false, std::clamp(load.diameter / size_, 0.5, 4.0));
    Add(Shape::Arrow, load.at, along, kFlowColor, true, 1.6);
}

void Simulation::ShowSymbols(const Study* study) {
    SymbolDrawing(*this, study).Run();
}

// --- Results ---

double Simulation::Scale(const Solved& solved, std::size_t step) const {
    if (solved.result.steps[step].displacement.empty()) {
        return 0.0;
    }
    double suggested = simulation::SuggestedScale(solved.result, step);
    if (solved.result.impact) { // The same for all moments, so that they can be compared.
        for (std::size_t i = 0; i < solved.result.steps.size(); ++i) {
            suggested = std::min(suggested, simulation::SuggestedScale(solved.result, i));
        }
    }
    switch (scale_->currentIndex()) {
    case 0: return suggested;
    case 1: return 3.0 * suggested;
    case 2: {
        const auto kind = solved.result.study.kind;
        // Shapes have no real size.
        return kind == StudyKind::Vibration || kind == StudyKind::Buckling ? simulation::SuggestedScale(solved.result, step) : 1.0;
    }
    default: return 0.0;
    }
}

viewport::ResultSurface Simulation::Surface(const Solved& solved, std::size_t step, Quantity quantity, double scale) const {
    const auto& result = solved.result;
    if (result.flow) {
        return FlowSurface(solved, quantity, flowView_->currentIndex(), 0.01 * cut_->value());
    }
    if (result.cooling && quantity != Quantity::Temperature) {
        return AirSurface(solved, quantity, flowView_->currentIndex(), 0.01 * cut_->value());
    }
    viewport::ResultSurface out;
    out.bodyId = result.study.bodyId;
    const auto all = simulation::ValuesOf(result, step, quantity);
    auto range = simulation::RangeOf(all);
    const bool modes = result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling;
    const double unit = modes && range.high.value > 0.0 ? range.high.value : 1.0; // The largest movement of a shape is 1.

    std::vector<int> place(result.mesh.nodes.size(), -1);
    const auto& moved = result.steps[step].displacement;
    const auto point = [&](int node) {
        const auto n = static_cast<std::size_t>(node);
        if (place[n] < 0) {
            place[n] = static_cast<int>(out.points.size());
            out.points.push_back(moved.empty() ? result.mesh.nodes[n] : Plus(result.mesh.nodes[n], moved[n], scale));
            out.values.push_back(all[n] / unit);
        }
        return place[n];
    };
    std::size_t first = 0;
    std::size_t end = result.mesh.faces.size();
    if (const int chosen = &solved == CurrentResult() ? part_->currentIndex() - 1 : -1; chosen >= 0 && static_cast<std::size_t>(chosen) < result.parts.size()) {
        first = result.parts[static_cast<std::size_t>(chosen)].faces.begin;
        end = result.parts[static_cast<std::size_t>(chosen)].faces.end;
    }
    for (std::size_t f = first; f < end; ++f) {
        for (const auto& t : result.mesh.faces[f].triangles) {
            const std::array<int, 6> p{point(t[0]), point(t[1]), point(t[2]), point(t[3]), point(t[4]), point(t[5])};
            out.triangles.push_back({p[0], p[3], p[5]});
            out.triangles.push_back({p[3], p[1], p[4]});
            out.triangles.push_back({p[5], p[4], p[2]});
            out.triangles.push_back({p[3], p[4], p[5]});
        }
    }
    // The scale covers the surface, which is all that can be seen. The highest stress and
    // temperature of a body are on its surface, except for heat that is made inside.
    range = simulation::RangeOf(out.values);
    out.low = range.low.value;
    out.high = range.high.value;
    if (result.impact && step > 0 && (quantity == Quantity::VonMises || quantity == Quantity::Safety || quantity == Quantity::Stretch)) {
        const auto moments = simulation::RangeOf(simulation::ValuesOf(result, 0, quantity)); // One scale for all moments
        out.low = std::min(out.low, moments.low.value);
        out.high = std::max(out.high, moments.high.value);
    }
    const QString symbol = modes ? QString() : QString::fromUtf8(simulation::UnitOf(quantity));
    QString title = modes ? tr("Movement") : tr(simulation::TitleOf(quantity));
    title += symbol.isEmpty() ? QString() : QStringLiteral("\n(%1)").arg(symbol);
    if (IsOutOfDate(result.study.id)) {
        title += QLatin1Char('\n') + tr("OUT OF DATE");
    }
    out.title = title.toStdString();
    out.lowIsBad = quantity == Quantity::Safety || quantity == Quantity::Life || quantity == Quantity::FatigueReserve;
    out.showMesh = mesh_->isChecked();
    if (extremes_->isChecked() && !modes) {
        const auto mark = [&](const QString& name, const simulation::Extreme& e) {
            const bool capped = quantity == Quantity::Safety && e.value >= simulation::kMaxSafety;
            const QString text = QStringLiteral("%1: %2%3 %4").arg(name, capped ? QStringLiteral(">") : QString(),
                                                                  QString::fromStdString(simulation::NumberText(e.value)), symbol);
            out.markers.push_back({out.points[static_cast<std::size_t>(e.node)], text.trimmed().toStdString(), e.node});
        };
        mark(tr("Min"), range.low);
        mark(tr("Max"), range.high);
    }
    return out;
}

kernel::BoundingBox Simulation::FlowRegion(const Solved& solved) const {
    kernel::BoundingBox region;
    region.min = {1.0e30, 1.0e30, 1.0e30};
    region.max = {-1.0e30, -1.0e30, -1.0e30};
    const auto& flow = *solved.result.flow;
    const auto take = [&region](const Vec3& p) {
        region.min = {std::min(region.min.x, p.x), std::min(region.min.y, p.y), std::min(region.min.z, p.z)};
        region.max = {std::max(region.max.x, p.x), std::max(region.max.y, p.y), std::max(region.max.z, p.z)};
    };
    for (const auto& patch : flow.mesh.patches) {
        if (patch.kind != simulation::FlowBoundary::Wall && patch.kind != simulation::FlowBoundary::Opening) {
            continue;
        }
        for (const auto& t : patch.triangles) {
            for (const int n : t) {
                take(flow.mesh.nodes[static_cast<std::size_t>(n)]);
            }
        }
    }
    const auto& loads = solved.result.study.loads;
    const auto wind = std::find_if(loads.begin(), loads.end(), [](const auto& l) { return l.kind == LoadKind::Wind; });
    if (wind != loads.end()) {
        // The space with the fluid is far larger than what is worth seeing.
        const double size = std::hypot(region.SizeX(), region.SizeY(), region.SizeZ());
        const Vec3 along = Unit(wind->direction);
        const double beside = 0.5 * size;
        const Vec3 low = region.min;
        const Vec3 high = region.max;
        take(Plus(low, {beside, beside, beside}, -1.0));
        take(Plus(high, {beside, beside, beside}));
        take(Plus(low, along, 1.5 * size));
        take(Plus(high, along, 1.5 * size));
    }
    return region;
}

viewport::ResultSurface Simulation::FlowSurface(const Solved& solved, Quantity quantity, int view, double part) const {
    const auto& result = solved.result;
    const auto& flow = *result.flow;
    const bool around = std::any_of(result.study.loads.begin(), result.study.loads.end(), [](const auto& l) { return l.kind == LoadKind::Wind; });
    const auto region = FlowRegion(solved);
    viewport::ResultSurface out;
    out.bodyId = result.study.bodyId;
    out.keepBody = around && view != kWalls;
    out.isCut = view > kWalls;
    out.showMesh = mesh_->isChecked() && view >= kWalls;
    const auto values = simulation::ValuesOf(result, 0, quantity);
    if (view == kWalls) {
        std::vector<int> place(flow.mesh.nodes.size(), -1);
        for (const auto& patch : flow.mesh.patches) {
            if (patch.kind != simulation::FlowBoundary::Wall) {
                continue;
            }
            for (const auto& t : patch.triangles) {
                std::array<int, 3> corners{};
                for (std::size_t i = 0; i < 3; ++i) {
                    const auto n = static_cast<std::size_t>(t[i]);
                    if (place[n] < 0) {
                        place[n] = static_cast<int>(out.points.size());
                        out.points.push_back(flow.mesh.nodes[n]);
                        out.values.push_back(values[n]);
                    }
                    corners[i] = place[n];
                }
                // Seen from the body or from the fluid, whichever is outside.
                out.triangles.push_back(around ? std::array{corners[0], corners[2], corners[1]} : corners);
            }
        }
    } else if (view > kWalls) {
        const Vec3 at{region.min.x + part * region.SizeX(), region.min.y + part * region.SizeY(), region.min.z + part * region.SizeZ()};
        const int axis = view - kWalls - 1;
        const Vec3 normal{axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
        auto cut = simulation::ClipTo(simulation::SliceFlow(flow.mesh, values, {at, normal}), region);
        out.points = std::move(cut.points);
        out.triangles = std::move(cut.triangles);
        out.values = std::move(cut.values);
    } else {
        const auto lines = simulation::ClipTo(solved.lines, region);
        for (const auto& line : lines) {
            out.lines.push_back({line.points, quantity == Quantity::FlowSpeed ? line.speeds : line.pressures});
        }
    }
    simulation::Range range;
    if (view == 0) {
        std::vector<double> all;
        for (const auto& line : out.lines) {
            all.insert(all.end(), line.values.begin(), line.values.end());
        }
        range = simulation::RangeOf(all);
    } else if (!out.values.empty()) {
        range = simulation::RangeOf(out.values);
    }
    out.low = range.low.value;
    out.high = range.high.value;
    const QString symbol = QString::fromUtf8(simulation::UnitOf(quantity));
    QString title = QStringLiteral("%1\n(%2)").arg(tr(simulation::TitleOf(quantity)), symbol);
    if (IsOutOfDate(result.study.id)) {
        title += QLatin1Char('\n') + tr("OUT OF DATE");
    }
    out.title = title.toStdString();
    if (extremes_->isChecked() && !out.values.empty()) {
        const auto mark = [&](const QString& name, const simulation::Extreme& e) {
            const QString text = QStringLiteral("%1: %2 %3").arg(name, QString::fromStdString(simulation::NumberText(e.value)), symbol);
            out.markers.push_back({out.points[static_cast<std::size_t>(e.node)], text.toStdString(), e.node});
        };
        mark(tr("Min"), range.low);
        mark(tr("Max"), range.high);
    }
    return out;
}

void Simulation::ShowResult() {
    const auto* solved = CurrentResult();
    const auto step = static_cast<std::size_t>(std::max(0, step_->currentIndex()));
    const auto quantity = static_cast<Quantity>(quantity_->currentData().toInt());
    shownScale_ = Scale(*solved, step);
    // At scale 0 and 1, so that the animation knows where the points rest and how they move.
    restPoints_ = Surface(*solved, step, quantity, 0.0).points;
    auto surface = Surface(*solved, step, quantity, shownScale_);
    movement_.resize(restPoints_.size());
    for (std::size_t i = 0; i < restPoints_.size(); ++i) {
        movement_[i] = Plus(surface.points[i], restPoints_[i], -1.0);
    }
    workspace_.viewport_->ShowResult(surface);
    if (animate_->isChecked() && shownScale_ != 0.0) {
        animation_.start();
    } else {
        animation_.stop();
        phase_ = 0.0;
    }
}

void Simulation::ClearResult() {
    animation_.stop();
    if (workspace_.viewport_) {
        workspace_.viewport_->ClearResult();
    }
}

std::vector<Vec3> Simulation::MovedPoints(double scale) const {
    std::vector<Vec3> points(restPoints_.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        points[i] = Plus(restPoints_[i], movement_[i], scale);
    }
    return points;
}

void Simulation::NextFrame() {
    const auto* solved = CurrentResult();
    if (!solved || !workspace_.viewport_ || !workspace_.viewport_->HasResult()) {
        animation_.stop();
        return;
    }
    if (solved->result.impact) { // Plays the moments, each long enough to see it.
        if (++phaseFrames_ < kFramesPerMoment) {
            return;
        }
        phaseFrames_ = 0;
        const QSignalBlocker quiet(step_);
        step_->setCurrentIndex(step_->currentIndex() + 1 < step_->count() ? step_->currentIndex() + 1 : 1);
        ShowResult();
        return;
    }
    phase_ += 2.0 * std::numbers::pi / kFramesPerTurn;
    const auto kind = solved->result.study.kind;
    // Shapes swing to both sides. Loads bend the part to one side only.
    const double at = kind == StudyKind::Vibration || kind == StudyKind::Buckling ? std::sin(phase_) : 0.5 - 0.5 * std::cos(phase_);
    workspace_.viewport_->MoveResult(MovedPoints(at));
}

// --- Report ---

std::string Simulation::ReportText() {
    const auto& solved = *CurrentResult();
    const auto& result = solved.result;
    std::vector<simulation::ReportPicture> pictures;
    const auto picture = [&](const viewport::ResultSurface& surface, const QString& title) {
        workspace_.viewport_->ShowResult(surface);
        QImage image = workspace_.viewport_->Picture();
        if (image.isNull()) {
            return;
        }
        if (image.width() > 1400) {
            image = image.scaledToWidth(1400, Qt::SmoothTransformation);
        }
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        pictures.push_back({title.toStdString(), bytes.toBase64().toStdString()});
    };
    const auto take = [&](std::size_t step, Quantity quantity, const QString& title) {
        const double scale = result.steps[step].displacement.empty() ? 0.0 : simulation::SuggestedScale(result, step);
        picture(Surface(solved, step, quantity, scale), title);
    };
    if (workspace_.viewport_ && !IsOutOfDate(result.study.id)) {
        ShowSymbols(nullptr);
        if (result.flow) {
            picture(FlowSurface(solved, Quantity::FlowSpeed, 0, 0.5), tr("Flow lines"));
            picture(FlowSurface(solved, Quantity::FlowPressure, kWalls, 0.5), tr("Pressure on the walls"));
        } else if (result.study.kind == StudyKind::Vibration || result.study.kind == StudyKind::Buckling) {
            for (std::size_t i = 0; i < result.steps.size() && i < 6; ++i) {
                take(i, Quantity::Displacement, tr("Shape %1").arg(i + 1));
            }
        } else if (result.warp) {
            take(0, Quantity::Displacement, tr("Shape after the print, with the movement enlarged"));
            take(1, Quantity::LayerLoad, tr("Load between layers, still on the print bed"));
        } else {
            for (const auto quantity : simulation::QuantitiesOf(result, 0)) {
                if (quantity == Quantity::VonMises || quantity == Quantity::Safety || quantity == Quantity::Displacement ||
                    quantity == Quantity::Temperature) {
                    take(0, quantity, tr(simulation::TitleOf(quantity)));
                }
            }
            if (result.cooling) {
                picture(AirSurface(solved, Quantity::AirTemperature, 0, 0.5), tr("The way of the air"));
                picture(AirSurface(solved, Quantity::AirTemperature, 3, 0.5), tr("Temperature of the air in a cut through the middle"));
            }
            if (result.impact) {
                pictures.push_back({tr("Force over time").toStdString(), CurvePicture(*result.impact)});
            } else if (result.steps.size() > 1) {
                take(1, Quantity::Displacement, tr("Movement that stays after the load is gone"));
                take(1, Quantity::Stretch, tr(simulation::TitleOf(Quantity::Stretch)));
            }
        }
        UpdateView();
    }
    return simulation::WriteReport(result, pictures);
}

void Simulation::OnReport() {
    const auto* solved = CurrentResult();
    if (!solved) {
        workspace_.Refuse(tr("Press Simulate first."));
        return;
    }
    if (IsOutOfDate(solved->result.study.id)) {
        workspace_.Refuse(tr("The study or the body has changed. Press Simulate again before you save a report."));
        return;
    }
    const QString name = QString::fromStdString(solved->result.study.name);
    const QString file = files::SaveFileName(&workspace_, tr("Save Report"), name + QStringLiteral(".html"),
                                             tr("Web Page (*.html);;PDF File (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    const bool pdf = QFileInfo(NameWithEnding(file)).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0;
    const std::string html = ReportText();
    const QByteArray text = pdf ? PdfOfPage(QString::fromStdString(html), name) : QByteArray::fromStdString(html);
    if (const auto written = WritePickedText(file, text); !written) {
        workspace_.Refuse(tr("The report could not be written to %1. %2").arg(ShownFile(file), QString::fromStdString(written.error)));
        return;
    }
    emit workspace_.StatusMessage(tr("Saved the report to %1.").arg(ShownFile(file)));
}

} // namespace spark3d::ui::desktop
