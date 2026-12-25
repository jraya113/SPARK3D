// Fit Freeform Surface: smooth surfaces over the sculpted regions of a scan.
#include "background_work.hpp"
#include "scan_panels.hpp"
#include "spark3d/document/free_surfaces.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using scan::RegionKind;

namespace {

constexpr std::size_t kMostChecked = 60;  // More surfaces than that are only made when the user chooses them.
constexpr double kLeastShare = 0.002;     // Of the freeform area. Smaller pieces are left out at first.
constexpr Color kCovered{150, 190, 235};  // Has a surface already
constexpr Color kFreeform{236, 170, 90};
constexpr Color kElsewhere{225, 228, 232};

struct FreePiece {
    std::vector<int> triangles;
    double area = 0.0;
    std::string text; // As a step names it
    bool isCovered = false;
};

double AreaOf(const scan::ScanMesh& mesh, const std::vector<int>& triangles) {
    double area = 0.0;
    for (const int t : triangles) {
        const auto& c = mesh.Corners()[static_cast<std::size_t>(t)];
        const auto &p = mesh.Points()[c[0]], &q = mesh.Points()[c[1]], &r = mesh.Points()[c[2]];
        const kernel::Vec3 u{q.x - p.x, q.y - p.y, q.z - p.z}, v{r.x - p.x, r.y - p.y, r.z - p.z};
        area += 0.5 * std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
    }
    return area;
}

/// How far the middle of a triangle is above the surface
double AwayFrom(const kernel::HeightSurface& surface, const scan::ScanMesh& mesh, int triangle) {
    const auto& c = mesh.Corners()[static_cast<std::size_t>(triangle)];
    const auto &p = mesh.Points()[c[0]], &q = mesh.Points()[c[1]], &r = mesh.Points()[c[2]];
    const auto in = surface.InPlace({(p.x + q.x + r.x) / 3.0, (p.y + q.y + r.y) / 3.0, (p.z + q.z + r.z) / 3.0});
    const auto at = surface.At(in.x, in.y);
    return (in.z - at.height) / std::sqrt(1.0 + at.slopeX * at.slopeX + at.slopeY * at.slopeY);
}

} // namespace

void DesktopWorkspace::OnFitFreeform() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Fit Freeform Surface");
    ParameterDialog panel(title, this);
    auto* body = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select a mesh"), OnlyBody(session_, selection_.bodyId, true));
    auto* list = new QListWidget(&panel);
    list->setObjectName(QStringLiteral("pieces"));
    list->setMinimumHeight(150);
    list->setMinimumWidth(330);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel.FitWidth();
    panel.AddWidget(list);
    auto* all = panel.AddButton(QStringLiteral("all"), tr("Check All"));
    auto* none = panel.AddButton(QStringLiteral("none"), tr("Check None"));
    auto* facts = panel.AddNote(QStringLiteral("facts"));
    auto* limit = panel.AddLength(QStringLiteral("limit"), tr("Stay within (0 = automatic):"), 0.0, 0.0, 1000.0);
    limit->setToolTip(tr("How far the scan may be from the surface. A larger distance gives a smoother surface."));
    auto* meeting = panel.AddChoice(QStringLiteral("meeting"), tr("Meet other surfaces:"),
                                    {tr("Not smoothly"), tr("Smoothly (tangent)"), tr("Very smoothly (same curvature)")});
    meeting->setCurrentIndex(static_cast<int>(scan::Meeting::Tangent));
    meeting->setToolTip(tr("Where the scan has no edge between two surfaces, the new one runs into the other. Edges stay edges."));
    auto* automatic = panel.AddCheck(QStringLiteral("autoExtend"), tr("Extend past edges by a suitable distance"), true);
    auto* extend = panel.AddLength(QStringLiteral("extendBy"), tr("Extend past edges by:"), 1.0, 0.0, 10000.0);
    auto* hide = panel.AddCheck(QStringLiteral("hideScan"), tr("Hide the scan afterwards"), true);

    using Settings = std::tuple<double, int, double>;
    OpenScan open;
    kernel::Shape scanShape;
    std::vector<FreePiece> pieces; // One for each row
    std::vector<std::string> neighborIds;
    std::vector<kernel::Shape> neighbors;
    std::optional<std::pair<int, Settings>> tried; // The row and the settings of `trial`
    std::optional<document::FittedFree> trial;
    QString trialProblem;
    bool isBusy = false, isStarted = false;

    const auto length = [this](double mm) { return viewport::LengthText(mm, Unit(), 3); };
    const auto settings = [&]() { return Settings{limit->value(), meeting->currentIndex(), automatic->isChecked() ? -1.0 : extend->value()}; };
    const auto options = [&]() {
        const auto [within, how, further] = settings();
        return scan::FreeformOptions{within, static_cast<scan::Meeting>(std::max(how, 0)), further};
    };
    const auto isChosen = [&](std::size_t i) { return list->item(static_cast<int>(i))->checkState() == Qt::Checked; };
    const auto paint = [&]() {
        TakeClicks(viewport_, !pieces.empty());
        if (!viewport_) {
            return;
        }
        if (!open.mesh || pieces.empty()) {
            viewport_->SetPainting(std::nullopt);
            return;
        }
        auto painting = Surface(*open.mesh);
        painting.colors.assign(open.mesh->Corners().size(), kElsewhere);
        const int row = list->currentRow();
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const bool isCurrent = static_cast<int>(i) == row && trial;
            const Color color = isChosen(i) ? kFreeform : pieces[i].isCovered ? kCovered : Pale(Pale(kFreeform));
            for (const int t : pieces[i].triangles) {
                painting.colors[static_cast<std::size_t>(t)] =
                    isCurrent ? DeviationColor(AwayFrom(trial->surface.surface.surface, *open.mesh, t), trial->surface.within, 4.0 * trial->surface.within) : color;
            }
        }
        viewport_->SetPainting(painting);
    };
    const auto refresh = [&]() {
        const bool has = !pieces.empty();
        list->setVisible(has);
        all->setVisible(has);
        none->setVisible(has);
        panel.SetShown(extend, !automatic->isChecked());
        QString text = open.problem;
        if (trial) {
            const auto& fit = trial->surface;
            text = tr("The scan is usually within %1 of this surface, and almost everywhere within %2. The limit is %3.")
                       .arg(length(fit.usual), length(fit.most), length(fit.within));
            if (!fit.keepsLimit) {
                text += u' ' + tr("The limit is not kept. The region may have edges, or triangles that are too large.");
            }
            if (fit.joined > 0.005) {
                text += u' ' + tr("It runs smoothly into other surfaces along %1 % of its border.").arg(std::lround(100.0 * fit.joined));
            }
        } else if (!trialProblem.isEmpty()) {
            text = trialProblem;
        } else if (has) {
            std::size_t chosen = 0;
            for (std::size_t i = 0; i < pieces.size(); ++i) {
                chosen += isChosen(i) ? 1 : 0;
            }
            text = tr("Surfaces to make: %1 of %2. Click one to try it and see in color how far the scan is from it.").arg(chosen).arg(pieces.size());
        } else if (open.mesh) {
            text = tr("No region of this scan is freeform. Use Find Regions to change them.");
        }
        facts->setText(text);
        facts->setVisible(!text.isEmpty());
        paint();
    };
    const auto start = [&]() {
        pieces.clear();
        neighborIds.clear();
        neighbors.clear();
        const QSignalBlocker quiet(list);
        list->clear();
        if (!open.HasRegions()) {
            return;
        }
        scanShape = session_.GetBodyShape(open.id).value;
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        std::vector<std::vector<int>> byRegion(open.regions.regions.size());
        for (std::size_t t = 0; t < open.regions.of.size(); ++t) {
            byRegion[static_cast<std::size_t>(open.regions.of[t])].push_back(static_cast<int>(t));
        }
        std::vector<std::string> known;
        for (const auto& step : session_.ListFeatures()) {
            if (step.type == document::FeatureType::FreeSurface && step.toolBodyId == open.id) {
                known.push_back(step.text);
            }
        }
        const kernel::Triangles mesh{open.mesh->Points(), open.mesh->Corners()};
        double whole = 0.0;
        for (std::size_t r = 0; r < byRegion.size(); ++r) {
            if (open.regions.regions[r].shape.kind != RegionKind::Free) {
                continue;
            }
            for (auto& part : open.mesh->FreePieces(byRegion[r])) {
                FreePiece piece;
                piece.triangles = std::move(part);
                piece.area = AreaOf(*open.mesh, piece.triangles);
                piece.text = document::TextOfTriangles(mesh, piece.triangles);
                piece.isCovered = std::find(known.begin(), known.end(), piece.text) != known.end();
                whole += piece.area;
                pieces.push_back(std::move(piece));
            }
        }
        std::stable_sort(pieces.begin(), pieces.end(), [](const auto& a, const auto& b) { return a.area > b.area; });
        for (const auto& each : session_.ListBodies()) {
            const auto shape = session_.GetBodyShape(each.id);
            if (shape && !kernel::IsMesh(shape.value) && session_.ValidateBody(each.id).solidCount == 0) {
                neighborIds.push_back(each.id);
                neighbors.push_back(shape.value);
            }
        }
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const auto& piece = pieces[i];
            const QString text = tr("Freeform, %1").arg(viewport::AreaText(piece.area, Unit()));
            auto* item = new QListWidgetItem(piece.isCovered ? tr("%1 (has a surface)").arg(text) : text, list);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            const bool isUseful = i < kMostChecked && piece.area >= kLeastShare * whole && !piece.isCovered;
            item->setCheckState(isUseful ? Qt::Checked : Qt::Unchecked);
        }
        QGuiApplication::restoreOverrideCursor();
    };
    const auto follow = [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        const std::string before = open.id;
        Follow(open, session_, *body, this, title);
        const bool isOther = open.id != before || !isStarted;
        isStarted = true;
        if (isOther) {
            FindMissing(open, this, title);
            start();
        }
        const int row = list->currentRow();
        const std::pair now{row, settings()};
        if (isOther || tried != now) {
            tried = now;
            trial.reset();
            trialProblem.clear();
            if (row >= 0 && row < static_cast<int>(pieces.size())) {
                const auto& piece = pieces[static_cast<std::size_t>(row)];
                auto made = kernel::Result<document::FittedFree>::Failure({});
                // Its own surface is no neighbor of a piece that is tried again.
                std::vector<kernel::Shape> others;
                const auto steps = session_.ListFeatures();
                for (std::size_t i = 0; i < neighbors.size(); ++i) {
                    const bool isOwn = std::any_of(steps.begin(), steps.end(), [&](const auto& f) { return f.outputBodyId == neighborIds[i] && f.text == piece.text; });
                    if (!isOwn) {
                        others.push_back(neighbors[i]);
                    }
                }
                if (Work(this, title, tr("Fitting the surface…"), piece.triangles.size(),
                         [&](const std::atomic<bool>&) { made = document::FitFreeSurface(scanShape, piece.text, others, options()); })) {
                    if (made) {
                        trial = std::move(made.value);
                    } else {
                        trialProblem = QString::fromStdString(made.error);
                    }
                }
            }
        }
        isBusy = false;
        refresh();
        if (isOther) {
            panel.FitSoon();
        }
    };
    const auto check = [&](bool on) {
        const QSignalBlocker quiet(list);
        for (int i = 0; i < list->count(); ++i) {
            list->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
        list->setCurrentRow(-1);
        follow();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    connect(body->button, &QToolButton::clicked, &panel, [this]() { TakeClicks(viewport_, false); });
    connect(all, &QPushButton::clicked, &panel, [&]() { check(true); });
    connect(none, &QPushButton::clicked, &panel, [&]() { check(false); });
    connect(list, &QListWidget::currentRowChanged, &panel, follow);
    connect(list, &QListWidget::itemChanged, &panel, refresh);
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::PlaceClicked, &panel, [&](double x, double y) {
            const auto at = open.HasRegions() && !isBusy ? viewport_->SurfacePoint(x, y) : std::nullopt;
            if (!at) {
                return;
            }
            const int triangle = open.mesh->TriangleAt(*at);
            const auto found = std::find_if(pieces.begin(), pieces.end(),
                                            [triangle](const auto& p) { return std::binary_search(p.triangles.begin(), p.triangles.end(), triangle); });
            if (found == pieces.end()) {
                panel.SetMessage(tr("This region is flat or round. Fit Surfaces gives it an exact surface."));
                return;
            }
            panel.SetMessage({});
            const int row = static_cast<int>(found - pieces.begin());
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
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (isChosen(i)) {
                return QString();
            }
        }
        return tr("Check at least one region in the list.");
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

    document::FreeSurfaceRequest request;
    request.scanBodyId = open.id;
    request.neighborBodyIds = neighborIds;
    request.options = options();
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (isChosen(i)) {
            request.pieces.push_back(pieces[i].triangles);
        }
    }
    const auto changed = session_.Copy(); // The regions and all surfaces are one undo step.
    if (open.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open.ToStore()));
    }
    auto made = kernel::Result<document::FreeSurfaces>::Failure({});
    if (!RunInBackground(this, title, tr("Fitting the surfaces…"), QStringLiteral("freeformProgress"),
                         [&](const std::atomic<bool>& stop) { made = document::MakeFreeSurfaces(*changed, request, &stop); })) {
        emit StatusMessage(tr("Cancelled. Nothing has changed."));
        return;
    }
    if (!made) {
        Refuse(QString::fromStdString(made.error));
        return;
    }
    QString text = tr("Freeform surfaces made: %1.").arg(made.value.made.size());
    const auto off = std::count_if(made.value.made.begin(), made.value.made.end(), [](const auto& each) { return !each.keepsLimit; });
    if (off > 0) {
        text += u' ' + tr("%1 of them are farther from the scan than the limit. Compare them with Scan Deviation.").arg(off);
    }
    if (made.value.failed > 0) {
        text += u' ' + tr("%1 could not be made: %2").arg(made.value.failed).arg(QString::fromStdString(made.value.problem));
    }
    if (Report(session_.Adopt("Fit Freeform Surface", *changed), text) && hide->isChecked()) {
        HideBodies({open.id});
        emit StatusMessage(text);
    }
}

} // namespace spark3d::ui::desktop
