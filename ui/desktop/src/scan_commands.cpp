// Find Regions, Place Scan and Scan Deviation: the commands for the mesh of a 3D scanner.
#include "scan_panels.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/scan/deviation.hpp"
#include "spark3d/scan/placing.hpp"
#include "spark3d/scan/regions.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using scan::RegionKind;

namespace {

constexpr std::size_t kMostSteps = 30; // That can be taken back in the panel
constexpr Color kLeftOut{150, 150, 150};

/// Colors the regions, and the chosen ones in a color of their own.
void Show(viewport::ViewportWidget* view, const OpenScan& open, const std::vector<int>& chosen) {
    if (!view) {
        return;
    }
    if (!open.HasRegions()) {
        view->SetPainting(std::nullopt);
        return;
    }
    static constexpr Color kChosen{250, 208, 40};
    auto colors = ColorsOf(open.regions);
    for (const int each : chosen) {
        colors[static_cast<std::size_t>(each)] = kChosen;
    }
    auto painting = Surface(*open.mesh);
    painting.colors.reserve(open.regions.of.size());
    for (const int region : open.regions.of) {
        painting.colors.push_back(colors[static_cast<std::size_t>(region)]);
    }
    view->SetPainting(painting);
}

} // namespace

/// The panel that divides a scan into regions
class RegionFinding {
public:
    explicit RegionFinding(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    bool BuildPanel();
    std::vector<int> Chosen();
    void Refresh();
    void Fill(const std::vector<int>& select);
    void Change(scan::Regions regions, const std::vector<int>& select);
    void OnInput();
    void ConnectTools();
    /// Runs a step that divides, with a window to stop it. `step` gets how to report.
    std::optional<scan::Regions> Divide(const QString& text, const std::function<scan::Result<scan::Regions>(const scan::Progress&)>& step);
    void OnFind();
    void OnSplit();
    void OnKindChosen(int index);
    void ConnectView();
    void OnViewportPlaceClicked(double x, double y);

    DesktopWorkspace& workspace_;
    QString title_;
    std::optional<ParameterDialog> panel_;
    PickField* body_ = nullptr;
    ValueBox* error_ = nullptr;
    ValueBox* smallest_ = nullptr;
    QPushButton* findButton_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* facts_ = nullptr;
    QComboBox* clicks_ = nullptr;
    ValueBox* brush_ = nullptr;
    QWidget* tools_ = nullptr;
    QPushButton* joinButton_ = nullptr;
    QPushButton* splitButton_ = nullptr;
    QComboBox* kind_ = nullptr;
    QPushButton* backButton_ = nullptr;
    OpenScan open_;
    std::vector<scan::Regions> before_; // What can be taken back
    bool isBusy_ = false; // While one step runs, no other may start.
    bool isChanged_ = false;
};

void RegionFinding::Run() {
    if (!BuildPanel()) {
        return;
    }

    /// Runs a step that divides, with a window to stop it. `step` gets how to report.
    ConnectTools();
    ConnectView();
    panel_->SetCheck([&]() { return open_.HasRegions() ? QString() : DesktopWorkspace::tr("Click Find Regions first."); });
    OnInput();
    const bool isAccepted = panel_->Run();
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPlaceClicks(false);
        workspace_.viewport_->SetPainting(std::nullopt);
    }
    workspace_.ResetPicking();
    if (isAccepted && isChanged_) {
        workspace_.Report(document::StoreScanRegions(workspace_.session_, open_.ToStore()),
                          DesktopWorkspace::tr("Regions: %1").arg(open_.regions.regions.size()));
    }
}

bool RegionFinding::BuildPanel() {
    if (!workspace_.RequireBodies()) {
        return false;
    }
    title_ = DesktopWorkspace::tr("Find Regions");
    panel_.emplace(title_, &workspace_);
    body_ = AddBody((*panel_), QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    error_ = panel_->AddLength(QStringLiteral("scanError"), DesktopWorkspace::tr("Scan error (0 = automatic):"), 0.0, 0.0, 1000.0);
    error_->setToolTip(DesktopWorkspace::tr(
        "How far the points of the scan may be from an exact shape. Raise it when flat sides come out as freeform, and lower it when sculpted surfaces break into round pieces."));
    smallest_ = panel_->AddLength(QStringLiteral("smallest"), DesktopWorkspace::tr("Smallest region (0 = automatic):"), 0.0, 0.0, 10000.0);
    smallest_->setToolTip(DesktopWorkspace::tr("About how wide a region has to be. Smaller ones join their neighbors."));
    findButton_ = panel_->AddButton(QStringLiteral("find"), title_);
    list_ = new QListWidget(&(*panel_));
    list_->setObjectName(QStringLiteral("regions"));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setMinimumHeight(170);
    panel_->AddWidget(list_);
    facts_ = panel_->AddNote(QStringLiteral("facts"));
    clicks_ = panel_->AddChoice(QStringLiteral("clicks"), DesktopWorkspace::tr("A click on the scan:"),
                                {DesktopWorkspace::tr("Chooses a region"), DesktopWorkspace::tr("Paints")});
    brush_ = panel_->AddLength(QStringLiteral("brush"), DesktopWorkspace::tr("Brush radius:"), 5.0, 0.001, 10000.0);
    tools_ = new QWidget(&(*panel_));
    auto* row = new QHBoxLayout(tools_);
    row->setContentsMargins(0, 0, 0, 0);
    const auto addTool = [&](const QString& name, const QString& text) {
        auto* button = new QPushButton(text, tools_);
        button->setObjectName(name);
        button->setAutoDefault(false); // Enter accepts the panel.
        row->addWidget(button);
        return button;
    };
    joinButton_ = addTool(QStringLiteral("join"), DesktopWorkspace::tr("Join"));
    joinButton_->setToolTip(DesktopWorkspace::tr("Makes one region of the chosen ones"));
    splitButton_ = addTool(QStringLiteral("split"), DesktopWorkspace::tr("Split"));
    splitButton_->setToolTip(DesktopWorkspace::tr("Looks for smaller regions inside of the chosen one"));
    panel_->AddWidget(tools_);
    kind_ = panel_->AddChoice(QStringLiteral("kind"), DesktopWorkspace::tr("Shape:"),
                              {DesktopWorkspace::tr("Freeform"), DesktopWorkspace::tr("Flat"), DesktopWorkspace::tr("Cylinder"),
                               DesktopWorkspace::tr("Cone"), DesktopWorkspace::tr("Ball"), DesktopWorkspace::tr("Ring"),
                               DesktopWorkspace::tr("What fits best")});
    backButton_ = panel_->AddButton(QStringLiteral("takeBack"), DesktopWorkspace::tr("Undo Last Change"));
    return true;
}

std::vector<int> RegionFinding::Chosen() {
    std::vector<int> rows;
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->isSelected()) {
            rows.push_back(i);
        }
    }
    return rows;
}

void RegionFinding::Refresh() {
    const auto rows = Chosen();
    const bool has = open_.HasRegions();
    const bool paints = clicks_->currentIndex() == 1;
    Show(workspace_.viewport_, open_, rows);
    TakeClicks(workspace_.viewport_, has);
    list_->setVisible(has);
    panel_->SetShown(clicks_, has);
    panel_->SetShown(brush_, has && paints);
    panel_->SetShown(kind_, has && rows.size() == 1);
    tools_->setVisible(has);
    backButton_->setVisible(has);
    joinButton_->setEnabled(rows.size() > 1);
    splitButton_->setEnabled(rows.size() == 1);
    backButton_->setEnabled(!before_.empty());
    findButton_->setEnabled(open_.mesh != nullptr);
    QString text = open_.problem;
    if (has && rows.size() == 1) {
        const auto& region = open_.regions.regions[static_cast<std::size_t>(rows.front())];
        const QSignalBlocker quiet(kind_);
        kind_->setCurrentIndex(static_cast<int>(region.shape.kind));
        text = region.shape.kind == RegionKind::Free
                   ? DesktopWorkspace::tr("No exact shape")
                   : DesktopWorkspace::tr("The scan is usually within %1 of it.").arg(viewport::LengthText(region.shape.error, workspace_.Unit(), 3));
    } else if (has && rows.empty()) {
        text = paints ? DesktopWorkspace::tr("Regions: %1. Choose the one to paint, or click to start a new one.").arg(list_->count())
                      : DesktopWorkspace::tr("Regions: %1. Click one on the scan or in the list. Ctrl adds another in the list.").arg(list_->count());
    } else if (!has && open_.mesh) {
        text = open_.mesh->IsExact()
                   ? DesktopWorkspace::tr(
                         "This mesh comes from a program, not from a scanner. If you want a solid, try Convert to Solid first.")
                   : DesktopWorkspace::tr("The points are scattered by about %1.")
                         .arg(viewport::LengthText(open_.mesh->Noise(), workspace_.Unit(), 3));
    }
    facts_->setText(text);
    facts_->setVisible(!text.isEmpty());
}

void RegionFinding::Fill(const std::vector<int>& select) {
    const QSignalBlocker quiet(list_);
    list_->clear();
    const auto colors = ColorsOf(open_.regions);
    for (std::size_t i = 0; i < open_.regions.regions.size(); ++i) {
        QPixmap color(14, 14);
        color.fill(QColor(colors[i][0], colors[i][1], colors[i][2]));
        auto* item = new QListWidgetItem(QIcon(color), Describe(open_.regions.regions[i], workspace_.Unit()), list_);
        item->setSelected(std::find(select.begin(), select.end(), static_cast<int>(i)) != select.end());
    }
    if (!select.empty()) {
        list_->scrollToItem(list_->item(select.back()));
    }
    Refresh();
    panel_->FitSoon();
}

void RegionFinding::Change(scan::Regions regions, const std::vector<int>& select) {
    before_.push_back(std::exchange(open_.regions, std::move(regions)));
    if (before_.size() > kMostSteps) {
        before_.erase(before_.begin());
    }
    isChanged_ = true;
    Fill(select);
}

void RegionFinding::OnInput() {
    if (isBusy_) {
        return;
    }
    isBusy_ = true;
    const std::string last = open_.id;
    Follow(open_, workspace_.session_, *body_, &workspace_, title_);
    isBusy_ = false;
    if (open_.id != last || last.empty()) {
        before_.clear();
        isChanged_ = false;
        Fill({});
    } else {
        Refresh();
    }
}

void RegionFinding::ConnectTools() {
    QObject::connect(&(*panel_), &ParameterDialog::ValueChanged, &(*panel_), [this]() { OnInput(); });
    QObject::connect(&(*panel_), &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_->ActiveField()); });
    QObject::connect(body_->button, &QToolButton::clicked, &(*panel_), [this]() { TakeClicks(workspace_.viewport_, false); });
    QObject::connect(list_, &QListWidget::itemSelectionChanged, &(*panel_), [this]() { Refresh(); });
    QObject::connect(findButton_, &QPushButton::clicked, &(*panel_), [this] { OnFind(); });
    QObject::connect(joinButton_, &QPushButton::clicked, &(*panel_), [&]() {
        if (const auto rows = Chosen(); rows.size() > 1 && !isBusy_) {
            Change(open_.mesh->Join(open_.regions, rows), {rows.front()});
        }
    });
    QObject::connect(splitButton_, &QPushButton::clicked, &(*panel_), [this] { OnSplit(); });
    QObject::connect(kind_, &QComboBox::activated, &(*panel_), [this](int index) { OnKindChosen(index); });
    QObject::connect(backButton_, &QPushButton::clicked, &(*panel_), [&]() {
        if (!before_.empty() && !isBusy_) {
            open_.regions = std::move(before_.back());
            before_.pop_back();
            Fill({});
        }
    });
}

std::optional<scan::Regions> RegionFinding::Divide(
    const QString& text, const std::function<scan::Result<scan::Regions>(const scan::Progress&)>& step) {
    auto found = scan::Result<scan::Regions>::Failure({});
    isBusy_ = true;
    const bool isDone = Work(&workspace_, title_, text, open_.mesh->Corners().size(),
                             [&](const std::atomic<bool>& stop) { found = step([&stop](double) { return !stop; }); });
    isBusy_ = false;
    panel_->SetMessage(isDone && !found ? QString::fromStdString(found.error) : QString());
    return isDone && found ? std::optional(std::move(found.value)) : std::nullopt;
}

void RegionFinding::OnFind() {
    if (isBusy_ || !open_.mesh) {
        return;
    }
    const scan::FindOptions options{error_->value(), smallest_->value() * smallest_->value()};
    if (auto found = Divide(DesktopWorkspace::tr("Finding the regions of the scan…"),
                            [&](const scan::Progress& progress) { return open_.mesh->Find(options, progress); })) {
        Change(std::move(*found), {});
    }
}

void RegionFinding::OnSplit() {
    const auto rows = Chosen();
    if (rows.size() != 1 || isBusy_) {
        return;
    }
    if (auto parts = Divide(DesktopWorkspace::tr("Looking for smaller regions…"),
                            [&](const scan::Progress& progress) { return open_.mesh->Split(open_.regions, rows.front(), progress); })) {
        if (parts->regions.size() == open_.regions.regions.size()) {
            panel_->SetMessage(DesktopWorkspace::tr("There are no smaller regions in it. Use Paints to divide it by hand."));
            return;
        }
        Change(std::move(*parts), {});
    }
}

void RegionFinding::OnKindChosen(int index) {
    const auto rows = Chosen();
    if (rows.size() != 1 || isBusy_) {
        return;
    }
    const auto wanted = index > static_cast<int>(RegionKind::Ring) ? std::nullopt : std::optional(static_cast<RegionKind>(index));
    auto treated = open_.mesh->Treat(open_.regions, rows.front(), wanted);
    const bool fits = !wanted || treated.regions[static_cast<std::size_t>(rows.front())].shape.kind == *wanted;
    panel_->SetMessage(fits ? QString() : DesktopWorkspace::tr("This shape does not fit the region."));
    if (fits) {
        Change(std::move(treated), rows);
    } else {
        Refresh();
    }
}

void RegionFinding::ConnectView() {
    if (workspace_.viewport_) {
        QObject::connect(workspace_.viewport_, &viewport::ViewportWidget::PlaceClicked, &(*panel_),
                         [this](double x, double y) { OnViewportPlaceClicked(x, y); });
    }
}

void RegionFinding::OnViewportPlaceClicked(double x, double y) {
    const auto at = open_.HasRegions() && !isBusy_ ? workspace_.viewport_->SurfacePoint(x, y) : std::nullopt;
    if (!at) {
        return;
    }
    const auto rows = Chosen();
    if (clicks_->currentIndex() == 1) {
        const int to = rows.size() == 1 ? rows.front() : -1;
        auto painted = open_.mesh->Paint(open_.regions, *at, brush_->value(), to);
        // The next click goes on with the same region, wherever it is now.
        const int now = painted.of[static_cast<std::size_t>(open_.mesh->TriangleAt(*at))];
        Change(std::move(painted), {now});
        return;
    }
    const int region = open_.regions.of[static_cast<std::size_t>(open_.mesh->TriangleAt(*at))];
    list_->setCurrentRow(region, QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier) ? QItemSelectionModel::Toggle
                                                                                                    : QItemSelectionModel::ClearAndSelect);
    Refresh();
}

void DesktopWorkspace::OnFindRegions() {
    if (!scan::CanFindRegions()) {
        Refuse(tr("This version cannot find regions. It was built without the CGAL library."));
        return;
    }
    RegionFinding(*this).Run();
}

/// The panel that moves a scan to the model
class ScanPlacing {
public:
    ScanPlacing(DesktopWorkspace& workspace, const QString& title) : workspace_(workspace), title_(title) {}

    void Run();

private:
    std::optional<scan::FittedShape> ShapeOf(std::size_t i);
    kernel::Result<scan::Motion> Motion();
    void Refresh();
    void OnInput();
    void ConnectView();
    void OnViewportPlaceClicked(double x, double y);
    void Finish();

    DesktopWorkspace& workspace_;
    const QString& title_;
    ParameterDialog panel_{title_, &workspace_};
    PickField* body_ = nullptr;
    QComboBox* clicks_ = nullptr;
    QLabel* note_ = nullptr;
    QComboBox* side_ = nullptr;
    QComboBox* turn_ = nullptr;
    OpenScan open_;
    std::array<int, 3> picked_;
    bool isBusy_ = false;
    std::array<Color, 3> kColors_;
};

void ScanPlacing::Run() {
    body_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    clicks_ = panel_.AddChoice(
        QStringLiteral("clicks"), DesktopWorkspace::tr("A click on the scan sets:"),
        {DesktopWorkspace::tr("The flat side"), DesktopWorkspace::tr("The direction"), DesktopWorkspace::tr("The center")});
    note_ = panel_.AddNote(QStringLiteral("facts"));
    note_->setTextFormat(Qt::RichText);
    side_ = panel_.AddChoice(QStringLiteral("side"), DesktopWorkspace::tr("The flat side is the:"),
                             {DesktopWorkspace::tr("Bottom"), DesktopWorkspace::tr("Top"), DesktopWorkspace::tr("Front"),
                              DesktopWorkspace::tr("Back"), DesktopWorkspace::tr("Left"), DesktopWorkspace::tr("Right")});
    turn_ = panel_.AddChoice(
        QStringLiteral("turn"), DesktopWorkspace::tr("Turn it by:"),
        {DesktopWorkspace::tr("0°"), DesktopWorkspace::tr("90°"), DesktopWorkspace::tr("180°"), DesktopWorkspace::tr("270°")});
    auto* clear = panel_.AddButton(QStringLiteral("startOver"), DesktopWorkspace::tr("Start Over"));

    picked_ = std::array<int, 3>{-1, -1, -1}; // The flat side, the direction and the center
    kColors_ = std::array<Color, 3>{{{250, 208, 40}, {214, 52, 52}, {40, 190, 70}}};

    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { OnInput(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_.ActiveField()); });
    QObject::connect(body_->button, &QToolButton::clicked, &panel_, [this]() { TakeClicks(workspace_.viewport_, false); });
    QObject::connect(clear, &QPushButton::clicked, &panel_, [&]() {
        picked_ = {-1, -1, -1};
        clicks_->setCurrentIndex(0);
        Refresh();
    });
    ConnectView();
    Finish();
}

std::optional<scan::FittedShape> ScanPlacing::ShapeOf(std::size_t i) {
    return picked_[i] < 0 ? std::nullopt : std::optional(open_.regions.regions[static_cast<std::size_t>(picked_[i])].shape);
}

kernel::Result<scan::Motion> ScanPlacing::Motion() {
    scan::Placing placing;
    const auto flat = ShapeOf(0);
    if (!flat) {
        return scan::Result<scan::Motion>::Failure("Click a flat region of the scan that shows where the bottom is");
    }
    placing.flat = *flat;
    placing.side = static_cast<scan::Side>(side_->currentIndex());
    placing.square = ShapeOf(1);
    placing.quarterTurns = turn_->currentIndex();
    placing.center = ShapeOf(2);
    return scan::MotionTo(placing, open_.mesh->Points());
}

void ScanPlacing::Refresh() {
    TakeClicks(workspace_.viewport_, open_.HasRegions());
    const std::array names{DesktopWorkspace::tr("Flat side"), DesktopWorkspace::tr("Direction"), DesktopWorkspace::tr("Center")};
    const std::array none{DesktopWorkspace::tr("click one"), DesktopWorkspace::tr("as it is"), DesktopWorkspace::tr("the middle of the scan")};
    QStringList lines;
    for (std::size_t i = 0; i < picked_.size(); ++i) {
        lines << Legend(kColors_[i],
                        DesktopWorkspace::tr("%1: %2").arg(
                            names[i], picked_[i] < 0 ? none[i]
                                                     : Describe(open_.regions.regions[static_cast<std::size_t>(picked_[i])],
                                                                workspace_.Unit())));
    }
    note_->setText(open_.mesh ? lines.join(QStringLiteral("<br>")) : open_.problem);
    const auto result = open_.mesh ? Motion() : scan::Result<scan::Motion>::Failure({});
    panel_.SetMessage(picked_[0] >= 0 && !result ? QString::fromStdString(result.error) : QString());
    if (!workspace_.viewport_) {
        return;
    }
    if (!open_.HasRegions()) {
        workspace_.viewport_->SetPainting(std::nullopt);
        return;
    }
    auto painting = Surface(*open_.mesh);
    const auto colors = ColorsOf(open_.regions);
    painting.colors.reserve(open_.regions.of.size());
    for (const int region : open_.regions.of) {
        Color color = Pale(colors[static_cast<std::size_t>(region)]); // So that what was clicked stands out
        for (std::size_t i = picked_.size(); i-- > 0;) {
            color = picked_[i] == region ? kColors_[i] : color;
        }
        painting.colors.push_back(color);
    }
    workspace_.viewport_->SetPainting(painting);
}

void ScanPlacing::OnInput() {
    if (isBusy_) {
        return;
    }
    isBusy_ = true;
    const std::string last = open_.id;
    Follow(open_, workspace_.session_, *body_, &workspace_, title_);
    if (open_.id != last) {
        picked_ = {-1, -1, -1};
        clicks_->setCurrentIndex(0);
    }
    FindMissing(open_, &workspace_, title_);
    isBusy_ = false;
    Refresh();
}

void ScanPlacing::ConnectView() {
    if (workspace_.viewport_) {
        QObject::connect(workspace_.viewport_, &viewport::ViewportWidget::PlaceClicked, &panel_,
                         [this](double x, double y) { OnViewportPlaceClicked(x, y); });
    }
}

void ScanPlacing::OnViewportPlaceClicked(double x, double y) {
    const auto at = open_.HasRegions() && !isBusy_ ? workspace_.viewport_->SurfacePoint(x, y) : std::nullopt;
    if (!at) {
        return;
    }
    const int region = open_.regions.of[static_cast<std::size_t>(open_.mesh->TriangleAt(*at))];
    const auto kind = open_.regions.regions[static_cast<std::size_t>(region)].shape.kind;
    const auto which = static_cast<std::size_t>(clicks_->currentIndex());
    const bool isRound = kind != RegionKind::Free && kind != RegionKind::Plane;
    const bool fits = which == 0 ? kind == RegionKind::Plane : which == 1 ? kind != RegionKind::Free && kind != RegionKind::Ball
                                                                          : isRound;
    if (!fits) {
        panel_.SetMessage(which == 0   ? DesktopWorkspace::tr("This region is not flat. Click a flat one.")
                          : which == 1 ? DesktopWorkspace::tr("Click a flat region, or one with an axis, for the direction.")
                                       : DesktopWorkspace::tr("Click a round region, such as a hole, for the center."));
        return;
    }
    picked_[which] = region;
    if (which < 2) {
        const QSignalBlocker quiet(clicks_);
        clicks_->setCurrentIndex(static_cast<int>(which) + 1);
    }
    Refresh();
}

void ScanPlacing::Finish() {
    panel_.SetCheck([&]() {
        if (!open_.mesh) {
            return open_.problem.isEmpty() ? DesktopWorkspace::tr("Select a mesh") : open_.problem;
        }
        const auto result = Motion();
        return result ? QString() : QString::fromStdString(result.error);
    });
    OnInput();
    const bool isAccepted = panel_.Run();
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPlaceClicks(false);
        workspace_.viewport_->SetPainting(std::nullopt);
    }
    workspace_.ResetPicking();
    const auto result = isAccepted && open_.mesh ? Motion() : scan::Result<scan::Motion>::Failure({});
    if (!result) {
        return;
    }
    document::FeatureNode move;
    move.type = document::FeatureType::MoveBody;
    move.name = "Place Scan";
    move.targetBodyId = open_.id;
    move.direction = result.value.axis;
    move.parameters = {{document::param::kFreeAxis, 1.0},
                       {document::param::kAngleDeg, result.value.angleDeg},
                       {document::param::kDx, result.value.shift.x},
                       {document::param::kDy, result.value.shift.y},
                       {document::param::kDz, result.value.shift.z}};
    const auto changed = workspace_.session_.Copy(); // The regions and the move are one undo step.
    if (open_.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open_.ToStore()));
    }
    const auto made = changed->AddFeature(move);
    if (workspace_.Report(made.ok ? workspace_.session_.Adopt("Place Scan", *changed) : made,
                          DesktopWorkspace::tr("Placed the scan.")) &&
        workspace_.viewport_) {
        workspace_.viewport_->FitAll();
    }
}

void DesktopWorkspace::OnPlaceScan() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Place Scan");
    ScanPlacing(*this, title).Run();
}

/// The panel that compares a scan with the model
class DeviationPanel {
public:
    DeviationPanel(DesktopWorkspace& workspace, const QString& title) : workspace_(workspace), title_(title) {}

    void Run();

private:
    void Measure();
    void Show();
    Color ColorOf(double d, double good, double most);
    void ShowColors(double good, double most);
    void ShowFacts(double good);

    DesktopWorkspace& workspace_;
    const QString& title_;
    ParameterDialog panel_{title_, &workspace_};
    PickField* scanBody_ = nullptr;
    PickField* modelBody_ = nullptr;
    ValueBox* tolerance_ = nullptr;
    ValueBox* full_ = nullptr;
    ValueBox* farthest_ = nullptr;
    QCheckBox* shown_ = nullptr;
    QLabel* note_ = nullptr;
    std::pair<std::string, std::string> compared_; // The bodies that `distances` belongs to
    std::vector<double> distances_;
    kernel::Triangles mesh_;
    QString problem_;
    double reach_ = 0.0; // Up to where the distances are known
    bool isBusy_ = false;
};

void DeviationPanel::Run() {
    const std::string scanned = OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true);
    scanBody_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"),
                        DesktopWorkspace::tr("Select the mesh of the scan"), scanned);
    modelBody_ = AddBody(panel_, QStringLiteral("modelBody"), DesktopWorkspace::tr("Model:"),
                         DesktopWorkspace::tr("Select the model to compare"),
                         OnlyBody(workspace_.session_, workspace_.selection_.bodyId, false));
    tolerance_ = panel_.AddLength(QStringLiteral("tolerance"), DesktopWorkspace::tr("Tolerance:"), 0.1, 0.0, 1000.0);
    full_ = panel_.AddLength(QStringLiteral("full"), DesktopWorkspace::tr("Full color at:"), 0.5, 0.0001, 10000.0);
    farthest_ = panel_.AddLength(QStringLiteral("farthest"), DesktopWorkspace::tr("Leave out what is farther than:"), 5.0, 0.001, 100000.0);
    farthest_->setToolTip(DesktopWorkspace::tr("Such as a table that was scanned with the part"));
    shown_ = panel_.AddCheck(QStringLiteral("showModel"), DesktopWorkspace::tr("Show the model too"), false);
    note_ = panel_.AddNote(QStringLiteral("facts"));
    note_->setTextFormat(Qt::RichText);
    panel_.OnlyClose();

    workspace_.RunCheck(panel_, [this]() { Show(); });
    workspace_.ShowHiddenBodies();
}

void DeviationPanel::Measure() {
    const auto scanShape = workspace_.session_.GetBodyShape(scanBody_->BodyId());
    const auto modelShape = workspace_.session_.GetBodyShape(modelBody_->BodyId());
    if (!scanShape || !kernel::IsMesh(scanShape.value)) {
        problem_ = DesktopWorkspace::tr("%1 is not a mesh. Pick the scan first.").arg(QString::fromStdString(scanBody_->BodyId()));
        return;
    }
    if (!modelShape) {
        problem_ = QString::fromStdString(modelShape.error);
        return;
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(modelShape.value);
    const double size = box ? std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()}) : 100.0;
    reach_ = std::max(farthest_->value(), 0.1 * size);
    mesh_ = kernel::TrianglesOf(scanShape.value);
    auto found = kernel::Result<std::vector<double>>::Failure({});
    const bool isDone = Work(&workspace_, title_, DesktopWorkspace::tr("Comparing the scan with the model…"),
                             mesh_.corners.size(), [&](const std::atomic<bool>&) {
                                 // So fine that the facets do not show up as deviations
                                 const auto model =
                                     kernel::MeshFromShape(modelShape.value, std::clamp(2.0e-5 * size, 1.0e-3, 0.05));
                                 found = model ? scan::DistancesTo(mesh_.points, model.value, reach_)
                                               : kernel::Result<std::vector<double>>::Failure(model.error);
                             });
    if (isDone && found) {
        distances_ = std::move(found.value);
    } else {
        problem_ = isDone ? QString::fromStdString(found.error) : DesktopWorkspace::tr("Cancelled. Pick the scan again to go on.");
    }
}

void DeviationPanel::Show() {
    if (isBusy_) {
        return;
    }
    const std::pair now{scanBody_->BodyId(), modelBody_->BodyId()};
    const bool hasBoth = !now.first.empty() && !now.second.empty();
    if (now != compared_ || (hasBoth && !distances_.empty() && farthest_->value() > reach_)) {
        isBusy_ = true;
        compared_ = now;
        distances_.clear();
        problem_.clear();
        if (hasBoth && now.first == now.second) {
            problem_ = DesktopWorkspace::tr("Pick two different bodies.");
        } else if (hasBoth) {
            Measure();
        }
        isBusy_ = false;
    }
    panel_.SetMessage(problem_);
    note_->setVisible(!distances_.empty());
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPainting(std::nullopt);
        std::vector<std::string> hidden(workspace_.hiddenBodies_.begin(), workspace_.hiddenBodies_.end());
        if (!distances_.empty() && !shown_->isChecked()) {
            hidden.push_back(now.second); // It would cover the colors where the scan is inside of it.
        }
        workspace_.viewport_->SetHiddenBodies(hidden);
    }
    if (distances_.empty()) {
        return;
    }
    const double good = tolerance_->value();
    const double most = std::max(full_->value(), good + 1.0e-6);
    ShowColors(good, most);
    ShowFacts(good);
}

Color DeviationPanel::ColorOf(double d, double good, double most) {
    return std::abs(d) <= farthest_->value() ? DeviationColor(d, good, most) : kLeftOut;
}

void DeviationPanel::ShowColors(double good, double most) {
    if (workspace_.viewport_) {
        viewport::Painting painting;
        for (const auto& p : mesh_.points) {
            painting.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        }
        painting.triangles = mesh_.corners;
        for (const double d : distances_) {
            painting.pointColors.push_back(ColorOf(d, good, most));
        }
        workspace_.viewport_->SetPainting(painting);
        QTimer::singleShot(0, workspace_.viewport_, [this, view = workspace_.viewport_]() { // The color of a selected scan would hide the others.
            const QSignalBlocker quiet(view);
            view->ClearSelection();
        });
    }
}

void DeviationPanel::ShowFacts(double good) {
    const auto found = scan::Summarize(distances_, good, farthest_->value());
    const auto length = [this](double mm) { return viewport::LengthText(mm, workspace_.Unit(), 3); };
    if (found.compared == 0) {
        note_->setText(DesktopWorkspace::tr("No point of the scan is near the model. Move the scan to where the model is, such as with Place Scan."));
        return;
    }
    const auto leftOut = 1.0 - static_cast<double>(found.compared) / static_cast<double>(distances_.size());
    QStringList lines{
        Legend(kGood, DesktopWorkspace::tr("Within the tolerance: %1").arg(Percent(found.within))),
        Legend(kBad,
               DesktopWorkspace::tr("The scan is outside of the model, at most by %1").arg(length(std::max(0.0, found.highest)))),
        Legend(kInside,
               DesktopWorkspace::tr("The scan is inside of the model, at most by %1").arg(length(std::max(0.0, -found.lowest)))),
        DesktopWorkspace::tr("Usual distance: %1, average: %2").arg(length(found.usual), length(found.mean)).toHtmlEscaped()};
    if (leftOut > 0.0) {
        lines << Legend(kLeftOut, DesktopWorkspace::tr("Left out: %1").arg(Percent(leftOut)));
    }
    note_->setText(lines.join(QStringLiteral("<br>")));
}

void DesktopWorkspace::OnScanDeviation() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Scan Deviation");
    DeviationPanel(*this, title).Run();
}

} // namespace spark3d::ui::desktop
