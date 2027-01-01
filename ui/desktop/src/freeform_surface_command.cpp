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

/// The panel that fits freeform surfaces to a scan
class FreeformFitting {
public:
    FreeformFitting(DesktopWorkspace& workspace, QString title) : workspace_(workspace), title_(std::move(title)) {}

    void Run();

private:
    using Settings = std::tuple<double, int, double>;

    void BuildPanel();
    QString Length(double mm);
    Settings SettingsNow();
    scan::FreeformOptions Options();
    bool IsChosen(std::size_t i);
    void Paint();
    void Refresh();
    void Start();
    void AddPieces(const std::vector<std::vector<int>>& byRegion, const kernel::Triangles& mesh, std::vector<std::string>& known, double& whole);
    void OnInput();
    void TryPiece(bool isOther, const std::pair<int, std::tuple<double, int, double>>& now, int row);
    void ConnectInputs();
    void CheckAll(bool on);
    void OnViewportPlaceClicked(double x, double y);
    void AddToDocument();

    DesktopWorkspace& workspace_;
    QString title_;
    ParameterDialog panel_{title_, &workspace_};
    PickField* body_ = nullptr;
    QListWidget* list_ = nullptr;
    QPushButton* allButton_ = nullptr;
    QPushButton* noneButton_ = nullptr;
    QLabel* facts_ = nullptr;
    ValueBox* limit_ = nullptr;
    QComboBox* meeting_ = nullptr;
    QCheckBox* automatic_ = nullptr;
    ValueBox* extend_ = nullptr;
    QCheckBox* hide_ = nullptr;
    OpenScan open_;
    kernel::Shape scanShape_;
    std::vector<FreePiece> pieces_; // One for each row
    std::vector<std::string> neighborIds_;
    std::vector<kernel::Shape> neighbors_;
    std::optional<std::pair<int, Settings>> tried_; // The row and the settings of `trial`
    std::optional<document::FittedFree> trial_;
    QString trialProblem_;
    bool isBusy_ = false;
    bool isStarted_ = false;
};

void FreeformFitting::Run() {
    body_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    list_ = new QListWidget(&panel_);
    list_->setObjectName(QStringLiteral("pieces"));
    list_->setMinimumHeight(150);
    list_->setMinimumWidth(330);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel_.FitWidth();
    panel_.AddWidget(list_);
    allButton_ = panel_.AddButton(QStringLiteral("all"), DesktopWorkspace::tr("Check All"));
    noneButton_ = panel_.AddButton(QStringLiteral("none"), DesktopWorkspace::tr("Check None"));
    facts_ = panel_.AddNote(QStringLiteral("facts"));
    limit_ = panel_.AddLength(QStringLiteral("limit"), DesktopWorkspace::tr("Stay within (0 = automatic):"), 0.0, 0.0, 1000.0);
    limit_->setToolTip(DesktopWorkspace::tr("How far the scan may be from the surface. A larger distance gives a smoother surface."));
    meeting_ = panel_.AddChoice(QStringLiteral("meeting"), DesktopWorkspace::tr("Meet other surfaces:"),
                                {DesktopWorkspace::tr("Not smoothly"), DesktopWorkspace::tr("Smoothly (tangent)"),
                                 DesktopWorkspace::tr("Very smoothly (same curvature)")});
    meeting_->setCurrentIndex(static_cast<int>(scan::Meeting::Tangent));
    meeting_->setToolTip(DesktopWorkspace::tr("Where the scan has no edge between two surfaces, the new one runs into the other. Edges stay edges."));
    automatic_ = panel_.AddCheck(QStringLiteral("autoExtend"), DesktopWorkspace::tr("Extend past edges by a suitable distance"), true);
    extend_ = panel_.AddLength(QStringLiteral("extendBy"), DesktopWorkspace::tr("Extend past edges by:"), 1.0, 0.0, 10000.0);
    hide_ = panel_.AddCheck(QStringLiteral("hideScan"), DesktopWorkspace::tr("Hide the scan afterwards"), true);

    isBusy_ = false;
    isStarted_ = false;

    ConnectInputs();
    panel_.SetCheck([&]() {
        if (!open_.mesh) {
            return open_.problem.isEmpty() ? DesktopWorkspace::tr("Select a mesh") : open_.problem;
        }
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (IsChosen(i)) {
                return QString();
            }
        }
        return DesktopWorkspace::tr("Check at least one region in the list.");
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

    AddToDocument();
}

void FreeformFitting::BuildPanel() {
    const QString title = DesktopWorkspace::tr("Fit Freeform Surface");
    body_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    list_ = new QListWidget(&panel_);
    list_->setObjectName(QStringLiteral("pieces"));
    list_->setMinimumHeight(150);
    list_->setMinimumWidth(330);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel_.FitWidth();
    panel_.AddWidget(list_);
    allButton_ = panel_.AddButton(QStringLiteral("all"), DesktopWorkspace::tr("Check All"));
    noneButton_ = panel_.AddButton(QStringLiteral("none"), DesktopWorkspace::tr("Check None"));
    facts_ = panel_.AddNote(QStringLiteral("facts"));
    limit_ = panel_.AddLength(QStringLiteral("limit"), DesktopWorkspace::tr("Stay within (0 = automatic):"), 0.0, 0.0, 1000.0);
    limit_->setToolTip(DesktopWorkspace::tr("How far the scan may be from the surface. A larger distance gives a smoother surface."));
    meeting_ = panel_.AddChoice(QStringLiteral("meeting"), DesktopWorkspace::tr("Meet other surfaces:"),
                                {DesktopWorkspace::tr("Not smoothly"), DesktopWorkspace::tr("Smoothly (tangent)"),
                                 DesktopWorkspace::tr("Very smoothly (same curvature)")});
    meeting_->setCurrentIndex(static_cast<int>(scan::Meeting::Tangent));
    meeting_->setToolTip(DesktopWorkspace::tr("Where the scan has no edge between two surfaces, the new one runs into the other. Edges stay edges."));
    automatic_ = panel_.AddCheck(QStringLiteral("autoExtend"), DesktopWorkspace::tr("Extend past edges by a suitable distance"), true);
    extend_ = panel_.AddLength(QStringLiteral("extendBy"), DesktopWorkspace::tr("Extend past edges by:"), 1.0, 0.0, 10000.0);
    hide_ = panel_.AddCheck(QStringLiteral("hideScan"), DesktopWorkspace::tr("Hide the scan afterwards"), true);
}

QString FreeformFitting::Length(double mm) {
    return viewport::LengthText(mm, workspace_.Unit(), 3);
}

FreeformFitting::Settings FreeformFitting::SettingsNow() {
    return Settings{limit_->value(), meeting_->currentIndex(), automatic_->isChecked() ? -1.0 : extend_->value()};
}

scan::FreeformOptions FreeformFitting::Options() {
    const auto [within, how, further] = SettingsNow();
    return scan::FreeformOptions{within, static_cast<scan::Meeting>(std::max(how, 0)), further};
}

bool FreeformFitting::IsChosen(std::size_t i) {
    return list_->item(static_cast<int>(i))->checkState() == Qt::Checked;
}

void FreeformFitting::Paint() {
    TakeClicks(workspace_.viewport_, !pieces_.empty());
    if (!workspace_.viewport_) {
        return;
    }
    if (!open_.mesh || pieces_.empty()) {
        workspace_.viewport_->SetPainting(std::nullopt);
        return;
    }
    auto painting = Surface(*open_.mesh);
    painting.colors.assign(open_.mesh->Corners().size(), kElsewhere);
    const int row = list_->currentRow();
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const bool isCurrent = static_cast<int>(i) == row && trial_;
        const Color color = IsChosen(i) ? kFreeform : pieces_[i].isCovered ? kCovered
                                                                           : Pale(Pale(kFreeform));
        for (const int t : pieces_[i].triangles) {
            painting.colors[static_cast<std::size_t>(t)] =
                isCurrent ? DeviationColor(AwayFrom(trial_->surface.surface.surface, *open_.mesh, t), trial_->surface.within,
                                           4.0 * trial_->surface.within)
                          : color;
        }
    }
    workspace_.viewport_->SetPainting(painting);
}

void FreeformFitting::Refresh() {
    const bool has = !pieces_.empty();
    list_->setVisible(has);
    allButton_->setVisible(has);
    noneButton_->setVisible(has);
    panel_.SetShown(extend_, !automatic_->isChecked());
    QString text = open_.problem;
    if (trial_) {
        const auto& fit = trial_->surface;
        text = DesktopWorkspace::tr("The scan is usually within %1 of this surface, and almost everywhere within %2. The limit is %3.")
                   .arg(Length(fit.usual), Length(fit.most), Length(fit.within));
        if (!fit.keepsLimit) {
            text += u' ' + DesktopWorkspace::tr("The limit is not kept. The region may have edges, or triangles that are too large.");
        }
        if (fit.joined > 0.005) {
            text += u' ' + DesktopWorkspace::tr("It runs smoothly into other surfaces along %1 % of its border.")
                               .arg(std::lround(100.0 * fit.joined));
        }
    } else if (!trialProblem_.isEmpty()) {
        text = trialProblem_;
    } else if (has) {
        std::size_t chosen = 0;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            chosen += IsChosen(i) ? 1 : 0;
        }
        text =
            DesktopWorkspace::tr("Surfaces to make: %1 of %2. Click one to try it and see in color how far the scan is from it.")
                .arg(chosen)
                .arg(pieces_.size());
    } else if (open_.mesh) {
        text = DesktopWorkspace::tr("No region of this scan is freeform. Use Find Regions to change them.");
    }
    facts_->setText(text);
    facts_->setVisible(!text.isEmpty());
    Paint();
}

void FreeformFitting::Start() {
    pieces_.clear();
    neighborIds_.clear();
    neighbors_.clear();
    const QSignalBlocker quiet(list_);
    list_->clear();
    if (!open_.HasRegions()) {
        return;
    }
    scanShape_ = workspace_.session_.GetBodyShape(open_.id).value;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    std::vector<std::vector<int>> byRegion(open_.regions.regions.size());
    for (std::size_t t = 0; t < open_.regions.of.size(); ++t) {
        byRegion[static_cast<std::size_t>(open_.regions.of[t])].push_back(static_cast<int>(t));
    }
    std::vector<std::string> known;
    for (const auto& step : workspace_.session_.ListFeatures()) {
        if (step.type == document::FeatureType::FreeSurface && step.toolBodyId == open_.id) {
            known.push_back(step.text);
        }
    }
    const kernel::Triangles mesh{open_.mesh->Points(), open_.mesh->Corners()};
    double whole = 0.0;
    AddPieces(byRegion, mesh, known, whole);
    std::stable_sort(pieces_.begin(), pieces_.end(), [](const auto& a, const auto& b) { return a.area > b.area; });
    for (const auto& each : workspace_.session_.ListBodies()) {
        const auto shape = workspace_.session_.GetBodyShape(each.id);
        if (shape && !kernel::IsMesh(shape.value) && workspace_.session_.ValidateBody(each.id).solidCount == 0) {
            neighborIds_.push_back(each.id);
            neighbors_.push_back(shape.value);
        }
    }
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        const auto& piece = pieces_[i];
        const QString text = DesktopWorkspace::tr("Freeform, %1").arg(viewport::AreaText(piece.area, workspace_.Unit()));
        auto* item = new QListWidgetItem(piece.isCovered ? DesktopWorkspace::tr("%1 (has a surface)").arg(text) : text, list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool isUseful = i < kMostChecked && piece.area >= kLeastShare * whole && !piece.isCovered;
        item->setCheckState(isUseful ? Qt::Checked : Qt::Unchecked);
    }
    QGuiApplication::restoreOverrideCursor();
}

void FreeformFitting::AddPieces(const std::vector<std::vector<int>>& byRegion, const kernel::Triangles& mesh,
                                std::vector<std::string>& known, double& whole) {
    for (std::size_t r = 0; r < byRegion.size(); ++r) {
        if (open_.regions.regions[r].shape.kind != RegionKind::Free) {
            continue;
        }
        for (auto& part : open_.mesh->FreePieces(byRegion[r])) {
            FreePiece piece;
            piece.triangles = std::move(part);
            piece.area = AreaOf(*open_.mesh, piece.triangles);
            piece.text = document::TextOfTriangles(mesh, piece.triangles);
            piece.isCovered = std::find(known.begin(), known.end(), piece.text) != known.end();
            whole += piece.area;
            pieces_.push_back(std::move(piece));
        }
    }
}

void FreeformFitting::OnInput() {
    if (isBusy_) {
        return;
    }
    isBusy_ = true;
    const std::string before = open_.id;
    Follow(open_, workspace_.session_, *body_, &workspace_, title_);
    const bool isOther = open_.id != before || !isStarted_;
    isStarted_ = true;
    if (isOther) {
        FindMissing(open_, &workspace_, title_);
        Start();
    }
    const int row = list_->currentRow();
    const std::pair now{row, SettingsNow()};
    TryPiece(isOther, now, row);
    isBusy_ = false;
    Refresh();
    if (isOther) {
        panel_.FitSoon();
    }
}

void FreeformFitting::TryPiece(bool isOther, const std::pair<int, std::tuple<double, int, double>>& now, int row) {
    if (isOther || tried_ != now) {
        tried_ = now;
        trial_.reset();
        trialProblem_.clear();
        if (row >= 0 && row < static_cast<int>(pieces_.size())) {
            const auto& piece = pieces_[static_cast<std::size_t>(row)];
            auto made = kernel::Result<document::FittedFree>::Failure({});
            // Its own surface is no neighbor of a piece that is tried again.
            std::vector<kernel::Shape> others;
            const auto steps = workspace_.session_.ListFeatures();
            for (std::size_t i = 0; i < neighbors_.size(); ++i) {
                const bool isOwn = std::any_of(steps.begin(), steps.end(), [&](const auto& f) {
                    return f.outputBodyId == neighborIds_[i] && f.text == piece.text;
                });
                if (!isOwn) {
                    others.push_back(neighbors_[i]);
                }
            }
            if (Work(&workspace_, title_, DesktopWorkspace::tr("Fitting the surface…"), piece.triangles.size(),
                     [&](const std::atomic<bool>&) { made = document::FitFreeSurface(scanShape_, piece.text, others, Options()); })) {
                if (made) {
                    trial_ = std::move(made.value);
                } else {
                    trialProblem_ = QString::fromStdString(made.error);
                }
            }
        }
    }
}

void FreeformFitting::ConnectInputs() {
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { OnInput(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
    QObject::connect(body_->button, &QToolButton::clicked, &panel_, [this]() { TakeClicks(workspace_.viewport_, false); });
    QObject::connect(allButton_, &QPushButton::clicked, &panel_, [&]() { CheckAll(true); });
    QObject::connect(noneButton_, &QPushButton::clicked, &panel_, [&]() { CheckAll(false); });
    QObject::connect(list_, &QListWidget::currentRowChanged, &panel_, [this]() { OnInput(); });
    QObject::connect(list_, &QListWidget::itemChanged, &panel_, [this]() { Refresh(); });
    if (workspace_.viewport_) {
        QObject::connect(workspace_.viewport_, &viewport::ViewportWidget::PlaceClicked, &panel_,
                         [this](double x, double y) { OnViewportPlaceClicked(x, y); });
    }
}

void FreeformFitting::CheckAll(bool on) {
    const QSignalBlocker quiet(list_);
    for (int i = 0; i < list_->count(); ++i) {
        list_->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    }
    list_->setCurrentRow(-1);
    OnInput();
}

void FreeformFitting::OnViewportPlaceClicked(double x, double y) {
    const auto at = open_.HasRegions() && !isBusy_ ? workspace_.viewport_->SurfacePoint(x, y) : std::nullopt;
    if (!at) {
        return;
    }
    const int triangle = open_.mesh->TriangleAt(*at);
    const auto found = std::find_if(pieces_.begin(), pieces_.end(),
                                    [triangle](const auto& p) { return std::binary_search(p.triangles.begin(), p.triangles.end(), triangle); });
    if (found == pieces_.end()) {
        panel_.SetMessage(DesktopWorkspace::tr("This region is flat or round. Fit Surfaces gives it an exact surface."));
        return;
    }
    panel_.SetMessage({});
    const int row = static_cast<int>(found - pieces_.begin());
    auto* item = list_->item(row);
    if (list_->currentRow() == row || item->checkState() == Qt::Unchecked) {
        item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    }
    list_->setCurrentRow(row);
    list_->scrollToItem(item);
}

void FreeformFitting::AddToDocument() {
    document::FreeSurfaceRequest request;
    request.scanBodyId = open_.id;
    request.neighborBodyIds = neighborIds_;
    request.options = Options();
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (IsChosen(i)) {
            request.pieces.push_back(pieces_[i].triangles);
        }
    }
    const auto changed = workspace_.session_.Copy(); // The regions and all surfaces are one undo step.
    if (open_.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open_.ToStore()));
    }
    auto made = kernel::Result<document::FreeSurfaces>::Failure({});
    if (!RunInBackground(&workspace_, title_, DesktopWorkspace::tr("Fitting the surfaces…"), QStringLiteral("freeformProgress"),
                         [&](const std::atomic<bool>& stop) { made = document::MakeFreeSurfaces(*changed, request, &stop); })) {
        emit workspace_.StatusMessage(DesktopWorkspace::tr("Cancelled. Nothing has changed."));
        return;
    }
    if (!made) {
        workspace_.Refuse(QString::fromStdString(made.error));
        return;
    }
    QString text = DesktopWorkspace::tr("Freeform surfaces made: %1.").arg(made.value.made.size());
    const auto off = std::count_if(made.value.made.begin(), made.value.made.end(), [](const auto& each) { return !each.keepsLimit; });
    if (off > 0) {
        text += u' ' + DesktopWorkspace::tr("%1 of them are farther from the scan than the limit. Compare them with Scan Deviation.").arg(off);
    }
    if (made.value.failed > 0) {
        text += u' ' + DesktopWorkspace::tr("%1 could not be made: %2").arg(made.value.failed).arg(QString::fromStdString(made.value.problem));
    }
    if (workspace_.Report(workspace_.session_.Adopt("Fit Freeform Surface", *changed), text) && hide_->isChecked()) {
        workspace_.HideBodies({open_.id});
        emit workspace_.StatusMessage(text);
    }
}

void DesktopWorkspace::OnFitFreeform() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Fit Freeform Surface");
    FreeformFitting(*this, title).Run();
}

} // namespace spark3d::ui::desktop
