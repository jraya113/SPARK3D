// Fit Surfaces: exact flat and round surfaces for the regions of a scan.
#include "scan_panels.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QGuiApplication>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace spark3d::ui::desktop {

using scan::RegionKind;

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;
constexpr std::size_t kMostAtOnce = 100; // More surfaces than that are only made when the user chooses them.

kernel::FittedSurface::Kind KindOf(RegionKind kind) {
    using Kind = kernel::FittedSurface::Kind;
    switch (kind) {
    case RegionKind::Cylinder: return Kind::Cylinder;
    case RegionKind::Cone: return Kind::Cone;
    case RegionKind::Ball: return Kind::Ball;
    case RegionKind::Ring: return Kind::Ring;
    case RegionKind::Plane:
    case RegionKind::Free: break;
    }
    return Kind::Plane;
}

const char* StepName(RegionKind kind) {
    switch (kind) {
    case RegionKind::Cylinder: return "Cylinder Surface";
    case RegionKind::Cone: return "Cone Surface";
    case RegionKind::Ball: return "Ball Surface";
    case RegionKind::Ring: return "Ring Surface";
    case RegionKind::Plane:
    case RegionKind::Free: break;
    }
    return "Flat Surface";
}

/// The step that makes a surface, with only the numbers that its kind has.
document::FeatureNode StepOf(const scan::ExactSurface& surface, double extend) {
    namespace param = document::param;
    const auto& shape = surface.shape;
    document::FeatureNode f;
    f.type = document::FeatureType::FittedSurface;
    f.name = StepName(shape.kind);
    f.plane = {shape.origin, shape.axis, surface.xAxis};
    f.parameters = {{param::kKind, static_cast<double>(KindOf(shape.kind))},
                    {param::kFromU, surface.u0},
                    {param::kToU, surface.u1},
                    {param::kFromV, surface.v0},
                    {param::kToV, surface.v1},
                    {param::kExtendBy, extend}};
    if (shape.kind == RegionKind::Plane) {
        f.parameters[param::kOffset] = 0.0;
        return f;
    }
    f.parameters[param::kFlipped] = surface.hollow ? 1.0 : 0.0;
    if (shape.kind == RegionKind::Cone) {
        f.parameters[param::kAngleDeg] = 2.0 * shape.halfAngle / kDegree;
    } else {
        f.parameters[param::kDiameter] = 2.0 * shape.radius;
    }
    if (shape.kind == RegionKind::Ring) {
        f.parameters[param::kRadius] = shape.tubeRadius;
    }
    return f;
}

/// Round numbers in the unit of the document
std::vector<double> StepsIn(document::LengthUnit unit) {
    if (unit == document::LengthUnit::Inch) {
        std::vector<double> steps{1.0, 0.5, 0.25, 0.125, 0.0625, 0.01};
        for (auto& step : steps) {
            step *= 25.4;
        }
        return steps;
    }
    return scan::ExactOptions{}.steps;
}

/// About a fiftieth of the scan, so that neighbors overlap across a rounded edge
double UsualExtension(const scan::ScanMesh& mesh) {
    double size = 0.0;
    if (!mesh.Points().empty()) {
        auto low = mesh.Points().front(), high = low;
        for (const auto& p : mesh.Points()) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        size = std::hypot(high.x - low.x, high.y - low.y, high.z - low.z);
    }
    const double wanted = 0.02 * size;
    const double unit = wanted > 0.0 ? std::pow(10.0, std::floor(std::log10(wanted))) : 1.0;
    return wanted > 5.0 * unit ? 5.0 * unit : wanted > 2.0 * unit ? 2.0 * unit : unit;
}

} // namespace

/// The panel that fits exact surfaces to a scan
class SurfaceFitting {
public:
    SurfaceFitting(DesktopWorkspace& workspace, QString title) : workspace_(workspace), title_(std::move(title)) {}

    void Run();

private:
    void BuildPanel();
    QString Length(double mm);
    const scan::ExactSurface* Current();
    QString TextOf(const scan::ExactSurface& surface);
    void Paint();
    void Refresh();
    void Compute();
    void Start();
    void LeaveSmallOnes();
    void OnInput();
    void ReadTypedSize(bool isOther, bool& isTyped);
    void CheckAll(bool on);
    void ConnectInputs();
    void OnViewportPlaceClicked(double x, double y);
    void Finish();

    DesktopWorkspace& workspace_;
    QString title_;
    ParameterDialog panel_{title_, &workspace_};
    PickField* body_ = nullptr;
    QListWidget* list_ = nullptr;
    QPushButton* allButton_ = nullptr;
    QPushButton* noneButton_ = nullptr;
    QLabel* facts_ = nullptr;
    ValueBox* diameter_ = nullptr;
    ValueBox* tube_ = nullptr;
    ValueBox* angle_ = nullptr;
    QPushButton* measured_ = nullptr;
    QCheckBox* directions_ = nullptr;
    QCheckBox* axes_ = nullptr;
    QCheckBox* sizes_ = nullptr;
    QCheckBox* places_ = nullptr;
    ValueBox* reach_ = nullptr;
    ValueBox* extend_ = nullptr;
    QCheckBox* hide_ = nullptr;
    OpenScan open_;
    std::vector<scan::ExactSurface> surfaces_; // One for each row
    std::map<int, scan::GivenSize> given_; // By region
    std::set<int> left_; // Regions without a check mark
    std::optional<std::tuple<bool, bool, bool, bool, double>> last_; // The options that `surfaces` belongs to
    bool isBusy_ = false;
};

void SurfaceFitting::Run() {
    BuildPanel();

    ConnectInputs();
    Finish();
}

void SurfaceFitting::BuildPanel() {
    body_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    list_ = new QListWidget(&panel_);
    list_->setObjectName(QStringLiteral("surfaces"));
    list_->setMinimumHeight(170);
    list_->setMinimumWidth(330);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel_.FitWidth();
    panel_.AddWidget(list_);
    allButton_ = panel_.AddButton(QStringLiteral("all"), DesktopWorkspace::tr("Check All"));
    noneButton_ = panel_.AddButton(QStringLiteral("none"), DesktopWorkspace::tr("Check None"));
    facts_ = panel_.AddNote(QStringLiteral("facts"));
    diameter_ = panel_.AddLength(QStringLiteral("diameter"), DesktopWorkspace::tr("Diameter:"), 10.0, 0.001, 100000.0);
    tube_ = panel_.AddLength(QStringLiteral("tubeRadius"), DesktopWorkspace::tr("Radius of the rounding:"), 1.0, 0.001, 100000.0);
    angle_ = panel_.AddAngle(QStringLiteral("coneAngle"), DesktopWorkspace::tr("Angle, from side to side:"), 90.0, 0.2, 179.8);
    measured_ = panel_.AddButton(QStringLiteral("asSuggested"), DesktopWorkspace::tr("Back to the Suggested Size"));
    directions_ = panel_.AddCheck(QStringLiteral("directions"), DesktopWorkspace::tr("Make parallel and square"), true);
    directions_->setToolTip(DesktopWorkspace::tr("Surfaces that are nearly parallel, square or along an axis become exactly so."));
    axes_ = panel_.AddCheck(QStringLiteral("axes"), DesktopWorkspace::tr("Share axes"), true);
    axes_->setToolTip(DesktopWorkspace::tr("Round surfaces that nearly have the same axis get exactly the same one."));
    sizes_ = panel_.AddCheck(QStringLiteral("sizes"), DesktopWorkspace::tr("Round the sizes"), true);
    sizes_->setToolTip(workspace_.Unit() == document::LengthUnit::Inch
                           ? DesktopWorkspace::tr("A hole that measures 0.3142 in becomes 8 mm.")
                           : DesktopWorkspace::tr("A hole that measures 7.98 mm becomes 8 mm."));
    places_ = panel_.AddCheck(QStringLiteral("places"), DesktopWorkspace::tr("Round the distances from the origin"), false);
    places_->setToolTip(DesktopWorkspace::tr("Use this after Place Scan."));
    reach_ = panel_.AddLength(QStringLiteral("reach"), DesktopWorkspace::tr("Move by at most (0 = automatic):"), 0.0, 0.0, 1000.0);
    reach_->setToolTip(DesktopWorkspace::tr("How far a surface may move away from the scan to become parallel, centered or round in size"));
    extend_ = panel_.AddLength(QStringLiteral("extendBy"), DesktopWorkspace::tr("Extend every side by:"), 1.0, 0.0, 10000.0);
    extend_->setToolTip(DesktopWorkspace::tr("Neighbors that overlap can be trimmed to a sharp edge."));
    hide_ = panel_.AddCheck(QStringLiteral("hideScan"), DesktopWorkspace::tr("Hide the scan afterwards"), true);
}

QString SurfaceFitting::Length(double mm) {
    return viewport::LengthText(mm, workspace_.Unit(), 3);
}

const scan::ExactSurface* SurfaceFitting::Current() {
    const int row = list_->currentRow();
    return row >= 0 && row < static_cast<int>(surfaces_.size()) ? &surfaces_[static_cast<std::size_t>(row)] : nullptr;
}

QString SurfaceFitting::TextOf(const scan::ExactSurface& surface) {
    auto region = open_.regions.regions[static_cast<std::size_t>(surface.region)];
    const QString before = Describe(region, workspace_.Unit());
    region.shape = surface.shape;
    const QString after = Describe(region, workspace_.Unit());
    return before == after ? after : DesktopWorkspace::tr("%1 (scan: %2)").arg(after, before.section(QStringLiteral(", "), -1));
}

void SurfaceFitting::Paint() {
    TakeClicks(workspace_.viewport_, open_.HasRegions());
    if (!workspace_.viewport_) {
        return;
    }
    if (!open_.HasRegions()) {
        workspace_.viewport_->SetPainting(std::nullopt);
        return;
    }
    static constexpr Color kChosen{250, 208, 40};
    const auto colors = ColorsOf(open_.regions);
    std::vector<Color> shown;
    for (const auto& color : colors) {
        shown.push_back(Pale(Pale(color)));
    }
    for (const auto& surface : surfaces_) {
        if (const auto region = static_cast<std::size_t>(surface.region); !left_.contains(surface.region)) {
            shown[region] = colors[region];
        }
    }
    if (const auto* chosen = Current()) {
        shown[static_cast<std::size_t>(chosen->region)] = kChosen;
    }
    auto painting = Surface(*open_.mesh);
    painting.colors.reserve(open_.regions.of.size());
    for (const int region : open_.regions.of) {
        painting.colors.push_back(shown[static_cast<std::size_t>(region)]);
    }
    workspace_.viewport_->SetPainting(painting);
}

void SurfaceFitting::Refresh() {
    const auto* chosen = Current();
    const bool has = !surfaces_.empty();
    list_->setVisible(has);
    allButton_->setVisible(has);
    noneButton_->setVisible(has);
    const auto kind = chosen ? chosen->shape.kind : RegionKind::Free;
    panel_.SetShown(diameter_, kind == RegionKind::Cylinder || kind == RegionKind::Ball || kind == RegionKind::Ring);
    panel_.SetShown(tube_, kind == RegionKind::Ring);
    panel_.SetShown(angle_, kind == RegionKind::Cone);
    measured_->setVisible(chosen && given_.contains(chosen->region));
    axes_->setEnabled(directions_->isChecked());
    QString text = open_.problem;
    if (chosen) {
        const QSignalBlocker quietDiameter(diameter_), quietTube(tube_), quietAngle(angle_);
        diameter_->setValue(2.0 * chosen->shape.radius);
        tube_->setValue(chosen->shape.tubeRadius);
        angle_->setValue(2.0 * chosen->shape.halfAngle / kDegree);
        QStringList why;
        if (chosen->isTurned) {
            why << DesktopWorkspace::tr("lined up");
        }
        if (chosen->isCentered) {
            why << DesktopWorkspace::tr("on a shared axis");
        }
        if (chosen->isRounded) {
            why << (given_.contains(chosen->region) ? DesktopWorkspace::tr("with your size") : DesktopWorkspace::tr("rounded"));
        }
        text = DesktopWorkspace::tr("The scan is usually within %1 of the surface.").arg(Length(chosen->shape.error));
        if (!why.isEmpty()) {
            text += u' ' + DesktopWorkspace::tr("It is %1, which moved it by up to %2.").arg(why.join(QStringLiteral(", ")), Length(chosen->moved));
        }
    } else if (has) {
        text = DesktopWorkspace::tr("Surfaces to make: %1 of %2. Click a region on the scan to add it or leave it out.")
                   .arg(surfaces_.size() - left_.size())
                   .arg(surfaces_.size());
    } else if (open_.mesh) {
        text = DesktopWorkspace::tr("No region of this scan is flat or round. Use Find Regions to change them.");
    }
    facts_->setText(text);
    facts_->setVisible(!text.isEmpty());
    Paint();
}

void SurfaceFitting::Compute() {
    scan::ExactOptions options;
    options.directions = directions_->isChecked();
    options.axes = axes_->isChecked();
    options.sizes = sizes_->isChecked();
    options.places = places_->isChecked();
    options.reach = reach_->value();
    options.steps = StepsIn(workspace_.Unit());
    std::vector<scan::GivenSize> typed;
    for (const auto& [region, size] : given_) {
        typed.push_back(size);
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    surfaces_ = open_.HasRegions() ? open_.mesh->Exact(open_.regions, options, typed) : std::vector<scan::ExactSurface>{};
    const auto area = [this](const scan::ExactSurface& surface) { return open_.regions.regions[static_cast<std::size_t>(surface.region)].area; };
    std::stable_sort(surfaces_.begin(), surfaces_.end(), [&area](const auto& a, const auto& b) { return area(a) > area(b); });
    QGuiApplication::restoreOverrideCursor();
    const QSignalBlocker quiet(list_);
    const int row = list_->currentRow();
    list_->clear();
    const auto colors = ColorsOf(open_.regions);
    for (const auto& surface : surfaces_) {
        const auto& color = colors[static_cast<std::size_t>(surface.region)];
        QPixmap icon(14, 14);
        icon.fill(QColor(color[0], color[1], color[2]));
        auto* item = new QListWidgetItem(QIcon(icon), TextOf(surface), list_);
        item->setToolTip(item->text());
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(left_.contains(surface.region) ? Qt::Unchecked : Qt::Checked);
    }
    list_->setCurrentRow(row < list_->count() ? row : -1);
}

void SurfaceFitting::Start() {
    given_.clear();
    left_.clear();
    last_.reset();
    if (!open_.mesh) {
        surfaces_.clear();
        const QSignalBlocker quiet(list_);
        list_->clear();
        return;
    }
    const QSignalBlocker quiet(extend_);
    extend_->setValue(UsualExtension(*open_.mesh));
}

void SurfaceFitting::LeaveSmallOnes() {
    // Hundreds of surfaces are of no use, and take long to make.
    const QSignalBlocker quiet(list_);
    for (std::size_t i = kMostAtOnce; i < surfaces_.size(); ++i) {
        left_.insert(surfaces_[i].region);
        list_->item(static_cast<int>(i))->setCheckState(Qt::Unchecked);
    }
}

void SurfaceFitting::OnInput() {
    if (isBusy_) {
        return;
    }
    isBusy_ = true;
    const std::string before = open_.id;
    Follow(open_, workspace_.session_, *body_, &workspace_, title_);
    const bool isOther = open_.id != before || !last_;
    if (isOther) {
        FindMissing(open_, &workspace_, title_);
        Start();
    }
    const std::tuple now{directions_->isChecked(), axes_->isChecked(), sizes_->isChecked(), places_->isChecked(), reach_->value()};
    // A size that was typed
    bool isTyped = false;
    ReadTypedSize(isOther, isTyped);
    if (open_.mesh && (isOther || isTyped || now != last_)) {
        last_ = now;
        Compute();
        if (isOther) {
            LeaveSmallOnes();
        }
    }
    isBusy_ = false;
    Refresh();
    if (isOther) {
        panel_.FitSoon();
    }
}

void SurfaceFitting::ReadTypedSize(bool isOther, bool& isTyped) {
    if (const auto* chosen = Current(); chosen && !isOther) {
        auto size = given_.contains(chosen->region) ? given_[chosen->region] : scan::GivenSize{chosen->region, {}, {}, {}};
        const auto take = [&](const ValueBox* box, double shown, double factor, std::optional<double>& to) {
            if (!box->isHidden() && std::abs(box->value() - shown) > 5.1e-4) { // The box rounds to three digits.
                to = box->value() * factor;
                isTyped = true;
            }
        };
        const auto& shape = chosen->shape;
        if (shape.kind == RegionKind::Cone) {
            take(angle_, 2.0 * shape.halfAngle / kDegree, 0.5 * kDegree, size.halfAngle);
        } else if (shape.kind != RegionKind::Plane) {
            take(diameter_, 2.0 * shape.radius, 0.5, size.radius);
        }
        if (shape.kind == RegionKind::Ring) {
            take(tube_, shape.tubeRadius, 1.0, size.tubeRadius);
        }
        if (isTyped) {
            given_[chosen->region] = size;
        }
    }
}

void SurfaceFitting::CheckAll(bool on) {
    left_.clear();
    const QSignalBlocker quiet(list_);
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        list_->item(static_cast<int>(i))->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        if (!on) {
            left_.insert(surfaces_[i].region);
        }
    }
    list_->setCurrentRow(-1);
    Refresh();
}

void SurfaceFitting::ConnectInputs() {
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { OnInput(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
    QObject::connect(body_->button, &QToolButton::clicked, &panel_, [this]() { TakeClicks(workspace_.viewport_, false); });
    QObject::connect(allButton_, &QPushButton::clicked, &panel_, [&]() { CheckAll(true); });
    QObject::connect(noneButton_, &QPushButton::clicked, &panel_, [&]() { CheckAll(false); });
    QObject::connect(measured_, &QPushButton::clicked, &panel_, [&]() {
        if (const auto* chosen = Current(); chosen && !isBusy_) {
            given_.erase(chosen->region);
            Compute();
            Refresh();
        }
    });
    QObject::connect(list_, &QListWidget::currentRowChanged, &panel_, [this]() { Refresh(); });
    QObject::connect(list_, &QListWidget::itemChanged, &panel_, [&](QListWidgetItem* item) {
        const int region = surfaces_[static_cast<std::size_t>(list_->row(item))].region;
        item->checkState() == Qt::Checked ? static_cast<void>(left_.erase(region)) : static_cast<void>(left_.insert(region));
        Refresh();
    });
    if (workspace_.viewport_) {
        QObject::connect(workspace_.viewport_, &viewport::ViewportWidget::PlaceClicked, &panel_,
                         [this](double x, double y) { OnViewportPlaceClicked(x, y); });
    }
}

void SurfaceFitting::OnViewportPlaceClicked(double x, double y) {
    const auto at = open_.HasRegions() && !isBusy_ ? workspace_.viewport_->SurfacePoint(x, y) : std::nullopt;
    if (!at) {
        return;
    }
    const int region = open_.regions.of[static_cast<std::size_t>(open_.mesh->TriangleAt(*at))];
    const auto found = std::find_if(surfaces_.begin(), surfaces_.end(), [region](const auto& s) { return s.region == region; });
    if (found == surfaces_.end()) {
        panel_.SetMessage(DesktopWorkspace::tr("This region is freeform. Only flat and round ones get an exact surface."));
        return;
    }
    panel_.SetMessage({});
    // The first click shows a region, and another one on it adds it or leaves it out.
    const int row = static_cast<int>(found - surfaces_.begin());
    auto* item = list_->item(row);
    if (list_->currentRow() == row || item->checkState() == Qt::Unchecked) {
        item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    }
    list_->setCurrentRow(row);
    list_->scrollToItem(item);
}

void SurfaceFitting::Finish() {
    panel_.SetCheck([&]() {
        if (!open_.mesh) {
            return open_.problem.isEmpty() ? DesktopWorkspace::tr("Select a mesh") : open_.problem;
        }
        return left_.size() < surfaces_.size() ? QString() : DesktopWorkspace::tr("Check at least one region in the list.");
    });
    OnInput();
    const bool isAccepted = panel_.Run();
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPlaceClicks(false);
        workspace_.viewport_->SetPainting(std::nullopt);
    }
    workspace_.ResetPicking();
    if (!isAccepted) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto changed = workspace_.session_.Copy(); // The regions and all surfaces are one undo step.
    if (open_.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open_.ToStore()));
    }
    std::size_t made = 0;
    std::string problem;
    for (const auto& surface : surfaces_) {
        if (left_.contains(surface.region)) {
            continue;
        }
        const auto added = changed->AddFeature(StepOf(surface, extend_->value()));
        made += added.ok ? 1 : 0;
        problem = added.ok ? problem : added.error;
    }
    QGuiApplication::restoreOverrideCursor();
    if (made == 0) {
        workspace_.Refuse(QString::fromStdString(problem));
        return;
    }
    const QString done = problem.empty() ? DesktopWorkspace::tr("Surfaces made: %1").arg(made)
                                         : DesktopWorkspace::tr("Surfaces made: %1. Some could not be made: %2")
                                               .arg(made)
                                               .arg(QString::fromStdString(problem));
    if (workspace_.Report(workspace_.session_.Adopt("Fit Surfaces", *changed), done) && hide_->isChecked()) {
        workspace_.HideBodies({open_.id});
        emit workspace_.StatusMessage(DesktopWorkspace::tr("%1. The scan is hidden.").arg(done));
    }
}

void DesktopWorkspace::OnFitSurfaces() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Fit Surfaces");
    SurfaceFitting(*this, title).Run();
}

} // namespace spark3d::ui::desktop
