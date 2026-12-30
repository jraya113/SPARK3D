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

void DesktopWorkspace::OnFitSurfaces() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Fit Surfaces");
    ParameterDialog panel(title, this);
    auto* body = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select a mesh"), OnlyBody(session_, selection_.bodyId, true));
    auto* list = new QListWidget(&panel);
    list->setObjectName(QStringLiteral("surfaces"));
    list->setMinimumHeight(170);
    list->setMinimumWidth(330);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel.FitWidth();
    panel.AddWidget(list);
    auto* all = panel.AddButton(QStringLiteral("all"), tr("Check All"));
    auto* none = panel.AddButton(QStringLiteral("none"), tr("Check None"));
    auto* facts = panel.AddNote(QStringLiteral("facts"));
    auto* diameter = panel.AddLength(QStringLiteral("diameter"), tr("Diameter:"), 10.0, 0.001, 100000.0);
    auto* tube = panel.AddLength(QStringLiteral("tubeRadius"), tr("Radius of the rounding:"), 1.0, 0.001, 100000.0);
    auto* angle = panel.AddAngle(QStringLiteral("coneAngle"), tr("Angle, from side to side:"), 90.0, 0.2, 179.8);
    auto* measured = panel.AddButton(QStringLiteral("asSuggested"), tr("Back to the Suggested Size"));
    auto* directions = panel.AddCheck(QStringLiteral("directions"), tr("Make parallel and square"), true);
    directions->setToolTip(tr("Surfaces that are nearly parallel, square or along an axis become exactly so."));
    auto* axes = panel.AddCheck(QStringLiteral("axes"), tr("Share axes"), true);
    axes->setToolTip(tr("Round surfaces that nearly have the same axis get exactly the same one."));
    auto* sizes = panel.AddCheck(QStringLiteral("sizes"), tr("Round the sizes"), true);
    sizes->setToolTip(Unit() == document::LengthUnit::Inch ? tr("A hole that measures 0.3142 in becomes 8 mm.") : tr("A hole that measures 7.98 mm becomes 8 mm."));
    auto* places = panel.AddCheck(QStringLiteral("places"), tr("Round the distances from the origin"), false);
    places->setToolTip(tr("Use this after Place Scan."));
    auto* reach = panel.AddLength(QStringLiteral("reach"), tr("Move by at most (0 = automatic):"), 0.0, 0.0, 1000.0);
    reach->setToolTip(tr("How far a surface may move away from the scan to become parallel, centered or round in size"));
    auto* extend = panel.AddLength(QStringLiteral("extendBy"), tr("Extend every side by:"), 1.0, 0.0, 10000.0);
    extend->setToolTip(tr("Neighbors that overlap can be trimmed to a sharp edge."));
    auto* hide = panel.AddCheck(QStringLiteral("hideScan"), tr("Hide the scan afterwards"), true);

    OpenScan open;
    std::vector<scan::ExactSurface> surfaces; // One for each row
    std::map<int, scan::GivenSize> given;     // By region
    std::set<int> left;                       // Regions without a check mark
    std::optional<std::tuple<bool, bool, bool, bool, double>> last; // The options that `surfaces` belongs to
    bool isBusy = false;

    const auto length = [this](double mm) { return viewport::LengthText(mm, Unit(), 3); };
    const auto current = [&]() -> const scan::ExactSurface* {
        const int row = list->currentRow();
        return row >= 0 && row < static_cast<int>(surfaces.size()) ? &surfaces[static_cast<std::size_t>(row)] : nullptr;
    };
    const auto textOf = [&](const scan::ExactSurface& surface) {
        auto region = open.regions.regions[static_cast<std::size_t>(surface.region)];
        const QString before = Describe(region, Unit());
        region.shape = surface.shape;
        const QString after = Describe(region, Unit());
        return before == after ? after : tr("%1 (scan: %2)").arg(after, before.section(QStringLiteral(", "), -1));
    };
    const auto paint = [&]() {
        TakeClicks(viewport_, open.HasRegions());
        if (!viewport_) {
            return;
        }
        if (!open.HasRegions()) {
            viewport_->SetPainting(std::nullopt);
            return;
        }
        static constexpr Color kChosen{250, 208, 40};
        const auto colors = ColorsOf(open.regions);
        std::vector<Color> shown;
        for (const auto& color : colors) {
            shown.push_back(Pale(Pale(color)));
        }
        for (const auto& surface : surfaces) {
            if (const auto region = static_cast<std::size_t>(surface.region); !left.contains(surface.region)) {
                shown[region] = colors[region];
            }
        }
        if (const auto* chosen = current()) {
            shown[static_cast<std::size_t>(chosen->region)] = kChosen;
        }
        auto painting = Surface(*open.mesh);
        painting.colors.reserve(open.regions.of.size());
        for (const int region : open.regions.of) {
            painting.colors.push_back(shown[static_cast<std::size_t>(region)]);
        }
        viewport_->SetPainting(painting);
    };
    const auto refresh = [&]() {
        const auto* chosen = current();
        const bool has = !surfaces.empty();
        list->setVisible(has);
        all->setVisible(has);
        none->setVisible(has);
        const auto kind = chosen ? chosen->shape.kind : RegionKind::Free;
        panel.SetShown(diameter, kind == RegionKind::Cylinder || kind == RegionKind::Ball || kind == RegionKind::Ring);
        panel.SetShown(tube, kind == RegionKind::Ring);
        panel.SetShown(angle, kind == RegionKind::Cone);
        measured->setVisible(chosen && given.contains(chosen->region));
        axes->setEnabled(directions->isChecked());
        QString text = open.problem;
        if (chosen) {
            const QSignalBlocker quietDiameter(diameter), quietTube(tube), quietAngle(angle);
            diameter->setValue(2.0 * chosen->shape.radius);
            tube->setValue(chosen->shape.tubeRadius);
            angle->setValue(2.0 * chosen->shape.halfAngle / kDegree);
            QStringList why;
            if (chosen->isTurned) {
                why << tr("lined up");
            }
            if (chosen->isCentered) {
                why << tr("on a shared axis");
            }
            if (chosen->isRounded) {
                why << (given.contains(chosen->region) ? tr("with your size") : tr("rounded"));
            }
            text = tr("The scan is usually within %1 of the surface.").arg(length(chosen->shape.error));
            if (!why.isEmpty()) {
                text += u' ' + tr("It is %1, which moved it by up to %2.").arg(why.join(QStringLiteral(", ")), length(chosen->moved));
            }
        } else if (has) {
            text = tr("Surfaces to make: %1 of %2. Click a region on the scan to add it or leave it out.")
                       .arg(surfaces.size() - left.size())
                       .arg(surfaces.size());
        } else if (open.mesh) {
            text = tr("No region of this scan is flat or round. Use Find Regions to change them.");
        }
        facts->setText(text);
        facts->setVisible(!text.isEmpty());
        paint();
    };
    const auto compute = [&]() {
        scan::ExactOptions options;
        options.directions = directions->isChecked();
        options.axes = axes->isChecked();
        options.sizes = sizes->isChecked();
        options.places = places->isChecked();
        options.reach = reach->value();
        options.steps = StepsIn(Unit());
        std::vector<scan::GivenSize> typed;
        for (const auto& [region, size] : given) {
            typed.push_back(size);
        }
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        surfaces = open.HasRegions() ? open.mesh->Exact(open.regions, options, typed) : std::vector<scan::ExactSurface>{};
        const auto area = [&open](const scan::ExactSurface& surface) { return open.regions.regions[static_cast<std::size_t>(surface.region)].area; };
        std::stable_sort(surfaces.begin(), surfaces.end(), [&area](const auto& a, const auto& b) { return area(a) > area(b); });
        QGuiApplication::restoreOverrideCursor();
        const QSignalBlocker quiet(list);
        const int row = list->currentRow();
        list->clear();
        const auto colors = ColorsOf(open.regions);
        for (const auto& surface : surfaces) {
            const auto& color = colors[static_cast<std::size_t>(surface.region)];
            QPixmap icon(14, 14);
            icon.fill(QColor(color[0], color[1], color[2]));
            auto* item = new QListWidgetItem(QIcon(icon), textOf(surface), list);
            item->setToolTip(item->text());
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(left.contains(surface.region) ? Qt::Unchecked : Qt::Checked);
        }
        list->setCurrentRow(row < list->count() ? row : -1);
    };
    const auto start = [&]() {
        given.clear();
        left.clear();
        last.reset();
        if (!open.mesh) {
            surfaces.clear();
            const QSignalBlocker quiet(list);
            list->clear();
            return;
        }
        const QSignalBlocker quiet(extend);
        extend->setValue(UsualExtension(*open.mesh));
    };
    const auto leaveSmallOnes = [&]() { // Hundreds of surfaces are of no use, and take long to make.
        const QSignalBlocker quiet(list);
        for (std::size_t i = kMostAtOnce; i < surfaces.size(); ++i) {
            left.insert(surfaces[i].region);
            list->item(static_cast<int>(i))->setCheckState(Qt::Unchecked);
        }
    };
    const auto follow = [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        const std::string before = open.id;
        Follow(open, session_, *body, this, title);
        const bool isOther = open.id != before || !last;
        if (isOther) {
            FindMissing(open, this, title);
            start();
        }
        const std::tuple now{directions->isChecked(), axes->isChecked(), sizes->isChecked(), places->isChecked(), reach->value()};
        // A size that was typed
        bool isTyped = false;
        if (const auto* chosen = current(); chosen && !isOther) {
            auto size = given.contains(chosen->region) ? given[chosen->region] : scan::GivenSize{chosen->region, {}, {}, {}};
            const auto take = [&](const ValueBox* box, double shown, double factor, std::optional<double>& to) {
                if (!box->isHidden() && std::abs(box->value() - shown) > 5.1e-4) { // The box rounds to three digits.
                    to = box->value() * factor;
                    isTyped = true;
                }
            };
            const auto& shape = chosen->shape;
            if (shape.kind == RegionKind::Cone) {
                take(angle, 2.0 * shape.halfAngle / kDegree, 0.5 * kDegree, size.halfAngle);
            } else if (shape.kind != RegionKind::Plane) {
                take(diameter, 2.0 * shape.radius, 0.5, size.radius);
            }
            if (shape.kind == RegionKind::Ring) {
                take(tube, shape.tubeRadius, 1.0, size.tubeRadius);
            }
            if (isTyped) {
                given[chosen->region] = size;
            }
        }
        if (open.mesh && (isOther || isTyped || now != last)) {
            last = now;
            compute();
            if (isOther) {
                leaveSmallOnes();
            }
        }
        isBusy = false;
        refresh();
        if (isOther) {
            panel.FitSoon();
        }
    };
    const auto check = [&](bool on) {
        left.clear();
        const QSignalBlocker quiet(list);
        for (std::size_t i = 0; i < surfaces.size(); ++i) {
            list->item(static_cast<int>(i))->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            if (!on) {
                left.insert(surfaces[i].region);
            }
        }
        list->setCurrentRow(-1);
        refresh();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    connect(body->button, &QToolButton::clicked, &panel, [this]() { TakeClicks(viewport_, false); });
    connect(all, &QPushButton::clicked, &panel, [&]() { check(true); });
    connect(none, &QPushButton::clicked, &panel, [&]() { check(false); });
    connect(measured, &QPushButton::clicked, &panel, [&]() {
        if (const auto* chosen = current(); chosen && !isBusy) {
            given.erase(chosen->region);
            compute();
            refresh();
        }
    });
    connect(list, &QListWidget::currentRowChanged, &panel, refresh);
    connect(list, &QListWidget::itemChanged, &panel, [&](QListWidgetItem* item) {
        const int region = surfaces[static_cast<std::size_t>(list->row(item))].region;
        item->checkState() == Qt::Checked ? static_cast<void>(left.erase(region)) : static_cast<void>(left.insert(region));
        refresh();
    });
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::PlaceClicked, &panel, [&](double x, double y) {
            const auto at = open.HasRegions() && !isBusy ? viewport_->SurfacePoint(x, y) : std::nullopt;
            if (!at) {
                return;
            }
            const int region = open.regions.of[static_cast<std::size_t>(open.mesh->TriangleAt(*at))];
            const auto found = std::find_if(surfaces.begin(), surfaces.end(), [region](const auto& s) { return s.region == region; });
            if (found == surfaces.end()) {
                panel.SetMessage(tr("This region is freeform. Only flat and round ones get an exact surface."));
                return;
            }
            panel.SetMessage({});
            // The first click shows a region, and another one on it adds it or leaves it out.
            const int row = static_cast<int>(found - surfaces.begin());
            auto* item = list->item(row);
            if (list->currentRow() == row || item->checkState() == Qt::Unchecked) {
                item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
            }
            list->setCurrentRow(row);
            list->scrollToItem(item);
        });
    }
    panel.SetCheck([&]() {
        if (!open.mesh) {
            return open.problem.isEmpty() ? tr("Select a mesh") : open.problem;
        }
        return left.size() < surfaces.size() ? QString() : tr("Check at least one region in the list.");
    });
    follow();
    const bool isAccepted = panel.Run();
    if (viewport_) {
        viewport_->SetPlaceClicks(false);
        viewport_->SetPainting(std::nullopt);
    }
    ResetPicking();
    if (!isAccepted) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto changed = session_.Copy(); // The regions and all surfaces are one undo step.
    if (open.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open.ToStore()));
    }
    std::size_t made = 0;
    std::string problem;
    for (const auto& surface : surfaces) {
        if (left.contains(surface.region)) {
            continue;
        }
        const auto added = changed->AddFeature(StepOf(surface, extend->value()));
        made += added.ok ? 1 : 0;
        problem = added.ok ? problem : added.error;
    }
    QGuiApplication::restoreOverrideCursor();
    if (made == 0) {
        Refuse(QString::fromStdString(problem));
        return;
    }
    const QString done = problem.empty() ? tr("Surfaces made: %1").arg(made)
                                         : tr("Surfaces made: %1. Some could not be made: %2").arg(made).arg(QString::fromStdString(problem));
    if (Report(session_.Adopt("Fit Surfaces", *changed), done) && hide->isChecked()) {
        HideBodies({open.id});
        emit StatusMessage(tr("%1. The scan is hidden.").arg(done));
    }
}

} // namespace spark3d::ui::desktop
