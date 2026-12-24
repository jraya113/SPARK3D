// Find Regions, Place Scan and Scan Deviation: the commands for the mesh of a 3D scanner.
#include "background_work.hpp"
#include "parameter_dialog.hpp"
#include "surface_painting.hpp"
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

constexpr std::size_t kQuickTriangles = 20000; // Up to here, there is nothing to wait for.
constexpr std::size_t kMostSteps = 30;         // That can be taken back in the panel
constexpr Color kLeftOut{150, 150, 150};

/// A color for each kind, in four shades, so that neighbors of the same kind can be told apart.
Color ColorOf(RegionKind kind, std::size_t shade) {
    static constexpr std::array<Color, 6> kColors{{{158, 164, 172}, {74, 144, 217}, {84, 176, 108}, {232, 146, 60}, {176, 106, 200}, {38, 172, 178}}};
    static constexpr std::array<double, 4> kShades{1.0, 0.8, 1.18, 0.66};
    Color color = kColors[static_cast<std::size_t>(kind)];
    for (auto& part : color) {
        part = static_cast<std::uint8_t>(std::min(255.0, part * kShades[shade % kShades.size()]));
    }
    return color;
}

viewport::Painting Surface(const scan::ScanMesh& mesh) {
    viewport::Painting painting;
    painting.points.reserve(mesh.Points().size());
    for (const auto& p : mesh.Points()) {
        painting.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
    painting.triangles = mesh.Corners();
    return painting;
}

/// The scan that a panel works on.
struct OpenScan {
    std::string id;
    std::unique_ptr<scan::ScanMesh> mesh;
    document::ScanRegions stored;
    scan::Regions regions;
    QString problem; // Why there is no mesh

    [[nodiscard]] bool HasRegions() const { return mesh && !regions.regions.empty(); }
    /// The regions as the document keeps them.
    [[nodiscard]] document::ScanRegions ToStore() const {
        auto out = stored;
        out.of = regions.of;
        out.kinds.clear();
        for (const auto& region : regions.regions) {
            out.kinds.push_back(static_cast<int>(region.shape.kind));
        }
        return out;
    }
};

/// Does something that takes a while with a large scan. Returns false when the user stopped it.
bool Work(QWidget* parent, const QString& title, const QString& text, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& work) {
    if (triangles > kQuickTriangles) {
        return RunInBackground(parent, title, text, QStringLiteral("scanProgress"), work);
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    work(std::atomic<bool>(false));
    QGuiApplication::restoreOverrideCursor();
    return true;
}

/// Opens the body of a pick field, unless it is open.
void Follow(OpenScan& open, const document::ICommandSession& session, const PickField& field, QWidget* parent, const QString& title) {
    const std::string id = field.items.empty() ? std::string() : field.BodyId();
    if (id == open.id) {
        return;
    }
    open = {};
    open.id = id;
    if (id.empty()) {
        return;
    }
    const auto shape = session.GetBodyShape(id);
    if (!shape || !kernel::IsMesh(shape.value)) {
        open.problem = DesktopWorkspace::tr("%1 is not a mesh. Import the scan as a mesh, or use Convert to Mesh.").arg(QString::fromStdString(id));
        return;
    }
    const auto triangles = kernel::TrianglesOf(shape.value);
    if (triangles.corners.empty()) {
        open.problem = DesktopWorkspace::tr("%1 has no triangles.").arg(QString::fromStdString(id));
        return;
    }
    auto stored = document::RegionsOf(session, id, triangles);
    std::unique_ptr<scan::ScanMesh> mesh;
    scan::Regions regions;
    const bool isDone = Work(parent, title, DesktopWorkspace::tr("Reading the scan…"), triangles.corners.size(), [&](const std::atomic<bool>& stop) {
        mesh = std::make_unique<scan::ScanMesh>(triangles);
        if (!stored.of.empty() && !stop) {
            std::vector<std::optional<RegionKind>> kinds;
            for (const int kind : stored.kinds) {
                kinds.emplace_back(static_cast<RegionKind>(kind));
            }
            regions = mesh->Fit(stored.of, kinds);
        }
    });
    if (!isDone) {
        open.problem = DesktopWorkspace::tr("Cancelled. Pick the scan again to go on.");
        return;
    }
    open.mesh = std::move(mesh);
    open.stored = std::move(stored);
    open.regions = std::move(regions);
}

QString NameOf(RegionKind kind) {
    switch (kind) {
    case RegionKind::Plane: return DesktopWorkspace::tr("Flat");
    case RegionKind::Cylinder: return DesktopWorkspace::tr("Cylinder");
    case RegionKind::Cone: return DesktopWorkspace::tr("Cone");
    case RegionKind::Ball: return DesktopWorkspace::tr("Ball");
    case RegionKind::Ring: return DesktopWorkspace::tr("Ring");
    case RegionKind::Free: break;
    }
    return DesktopWorkspace::tr("Freeform");
}

QString Describe(const scan::Region& region, document::LengthUnit unit) {
    const auto length = [unit](double mm) { return viewport::LengthText(mm, unit, 2); };
    const auto& shape = region.shape;
    const QString across = QStringLiteral("⌀ ") + length(2.0 * shape.radius);
    switch (shape.kind) {
    case RegionKind::Cylinder:
        return region.hollow ? DesktopWorkspace::tr("Cylinder, inside, %1").arg(across) : DesktopWorkspace::tr("Cylinder, outside, %1").arg(across);
    case RegionKind::Ball: return DesktopWorkspace::tr("Ball, %1").arg(across);
    case RegionKind::Cone:
        return DesktopWorkspace::tr("Cone, %1° across").arg(2.0 * shape.halfAngle * 180.0 / std::numbers::pi, 0, 'f', 1);
    case RegionKind::Ring: return DesktopWorkspace::tr("Ring, %1, rounded by %2").arg(across, length(shape.tubeRadius));
    case RegionKind::Plane:
    case RegionKind::Free: break;
    }
    return DesktopWorkspace::tr("%1, about %2 across").arg(NameOf(shape.kind), length(std::sqrt(region.area)));
}

/// The colors of the regions, each kind counted on its own.
std::vector<Color> ColorsOf(const scan::Regions& regions) {
    std::array<std::size_t, 6> counts{};
    std::vector<Color> colors;
    for (const auto& region : regions.regions) {
        colors.push_back(ColorOf(region.shape.kind, counts[static_cast<std::size_t>(region.shape.kind)]++));
    }
    return colors;
}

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

/// The first body that is a mesh, or that is not one, when there is only one of them.
std::string OnlyBody(const document::ICommandSession& session, const std::string& selected, bool isMesh) {
    std::vector<std::string> fitting;
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (shape && kernel::IsMesh(shape.value) == isMesh) {
            fitting.push_back(body.id);
        }
    }
    if (std::find(fitting.begin(), fitting.end(), selected) != fitting.end()) {
        return selected;
    }
    return fitting.size() == 1 ? fitting.front() : std::string();
}

PickField* AddBody(ParameterDialog& panel, const QString& name, const QString& label, const QString& request, const std::string& id) {
    PickField wanted;
    wanted.request = request;
    wanted.kinds = {viewport::SelectionKind::Body};
    auto* field = panel.AddPickField(name, label, wanted);
    if (!id.empty()) {
        panel.SetItems(field, {{viewport::SelectionKind::Body, id, {}, -1, id}});
    }
    return field;
}

/// Sends clicks on the scan to a panel while there are regions, and draws no selection over the colors.
void TakeClicks(viewport::ViewportWidget* view, bool on) {
    if (!view) {
        return;
    }
    view->SetPlaceClicks(on);
    if (on) {
        QTimer::singleShot(0, view, [view]() {
            const QSignalBlocker quiet(view);
            view->ClearSelection();
        });
    }
}

} // namespace

void DesktopWorkspace::OnFindRegions() {
    if (!scan::CanFindRegions()) {
        Refuse(tr("This version cannot find regions. It was built without the CGAL library."));
        return;
    }
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Find Regions");
    ParameterDialog panel(title, this);
    auto* body = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select a mesh"), OnlyBody(session_, selection_.bodyId, true));
    auto* error = panel.AddLength(QStringLiteral("scanError"), tr("Scan error (0 = automatic):"), 0.0, 0.0, 1000.0);
    error->setToolTip(tr("How far the points of the scan may be from an exact shape. Raise it when flat sides come out as freeform, and lower it when sculpted surfaces break into round pieces."));
    auto* smallest = panel.AddLength(QStringLiteral("smallest"), tr("Smallest region (0 = automatic):"), 0.0, 0.0, 10000.0);
    smallest->setToolTip(tr("About how wide a region has to be. Smaller ones join their neighbors."));
    auto* find = panel.AddButton(QStringLiteral("find"), title);
    auto* list = new QListWidget(&panel);
    list->setObjectName(QStringLiteral("regions"));
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setMinimumHeight(170);
    panel.AddWidget(list);
    auto* facts = panel.AddNote(QStringLiteral("facts"));
    auto* clicks = panel.AddChoice(QStringLiteral("clicks"), tr("A click on the scan:"), {tr("Chooses a region"), tr("Paints")});
    auto* brush = panel.AddLength(QStringLiteral("brush"), tr("Brush radius:"), 5.0, 0.001, 10000.0);
    auto* tools = new QWidget(&panel);
    auto* row = new QHBoxLayout(tools);
    row->setContentsMargins(0, 0, 0, 0);
    const auto addTool = [&](const QString& name, const QString& text) {
        auto* button = new QPushButton(text, tools);
        button->setObjectName(name);
        button->setAutoDefault(false); // Enter accepts the panel.
        row->addWidget(button);
        return button;
    };
    auto* join = addTool(QStringLiteral("join"), tr("Join"));
    join->setToolTip(tr("Makes one region of the chosen ones"));
    auto* split = addTool(QStringLiteral("split"), tr("Split"));
    split->setToolTip(tr("Looks for smaller regions inside of the chosen one"));
    panel.AddWidget(tools);
    auto* kind = panel.AddChoice(QStringLiteral("kind"), tr("Shape:"),
                                 {tr("Freeform"), tr("Flat"), tr("Cylinder"), tr("Cone"), tr("Ball"), tr("Ring"), tr("What fits best")});
    auto* back = panel.AddButton(QStringLiteral("takeBack"), tr("Undo Last Change"));

    OpenScan open;
    std::vector<scan::Regions> before; // What can be taken back
    bool isBusy = false;               // While one step runs, no other may start.
    bool isChanged = false;

    const auto chosen = [&]() {
        std::vector<int> rows;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->isSelected()) {
                rows.push_back(i);
            }
        }
        return rows;
    };
    const auto refresh = [&]() {
        const auto rows = chosen();
        const bool has = open.HasRegions();
        const bool paints = clicks->currentIndex() == 1;
        Show(viewport_, open, rows);
        TakeClicks(viewport_, has);
        list->setVisible(has);
        panel.SetShown(clicks, has);
        panel.SetShown(brush, has && paints);
        panel.SetShown(kind, has && rows.size() == 1);
        tools->setVisible(has);
        back->setVisible(has);
        join->setEnabled(rows.size() > 1);
        split->setEnabled(rows.size() == 1);
        back->setEnabled(!before.empty());
        find->setEnabled(open.mesh != nullptr);
        QString text = open.problem;
        if (has && rows.size() == 1) {
            const auto& region = open.regions.regions[static_cast<std::size_t>(rows.front())];
            const QSignalBlocker quiet(kind);
            kind->setCurrentIndex(static_cast<int>(region.shape.kind));
            text = region.shape.kind == RegionKind::Free
                       ? tr("No exact shape")
                       : tr("The scan is usually within %1 of it.").arg(viewport::LengthText(region.shape.error, Unit(), 3));
        } else if (has && rows.empty()) {
            text = paints ? tr("Regions: %1. Choose the one to paint, or click to start a new one.").arg(list->count())
                          : tr("Regions: %1. Click one on the scan or in the list. Ctrl adds another in the list.").arg(list->count());
        } else if (!has && open.mesh) {
            text = open.mesh->IsExact()
                       ? tr("This mesh comes from a program, not from a scanner. If you want a solid, try Convert to Solid first.")
                       : tr("The points are scattered by about %1.").arg(viewport::LengthText(open.mesh->Noise(), Unit(), 3));
        }
        facts->setText(text);
        facts->setVisible(!text.isEmpty());
    };
    const auto fill = [&](const std::vector<int>& select) {
        const QSignalBlocker quiet(list);
        list->clear();
        const auto colors = ColorsOf(open.regions);
        for (std::size_t i = 0; i < open.regions.regions.size(); ++i) {
            QPixmap color(14, 14);
            color.fill(QColor(colors[i][0], colors[i][1], colors[i][2]));
            auto* item = new QListWidgetItem(QIcon(color), Describe(open.regions.regions[i], Unit()), list);
            item->setSelected(std::find(select.begin(), select.end(), static_cast<int>(i)) != select.end());
        }
        if (!select.empty()) {
            list->scrollToItem(list->item(select.back()));
        }
        refresh();
        panel.FitSoon();
    };
    const auto change = [&](scan::Regions regions, const std::vector<int>& select) {
        before.push_back(std::exchange(open.regions, std::move(regions)));
        if (before.size() > kMostSteps) {
            before.erase(before.begin());
        }
        isChanged = true;
        fill(select);
    };
    const auto follow = [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        const std::string last = open.id;
        Follow(open, session_, *body, this, title);
        isBusy = false;
        if (open.id != last || last.empty()) {
            before.clear();
            isChanged = false;
            fill({});
        } else {
            refresh();
        }
    };
    /// Runs a step that divides, with a window to stop it. `step` gets how to report.
    const auto divide = [&](const QString& text, const std::function<scan::Result<scan::Regions>(const scan::Progress&)>& step) {
        auto found = scan::Result<scan::Regions>::Failure({});
        isBusy = true;
        const bool isDone = Work(this, title, text, open.mesh->Corners().size(),
                                 [&](const std::atomic<bool>& stop) { found = step([&stop](double) { return !stop; }); });
        isBusy = false;
        panel.SetMessage(isDone && !found ? QString::fromStdString(found.error) : QString());
        return isDone && found ? std::optional(std::move(found.value)) : std::nullopt;
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    connect(body->button, &QToolButton::clicked, &panel, [this]() { TakeClicks(viewport_, false); });
    connect(list, &QListWidget::itemSelectionChanged, &panel, refresh);
    connect(find, &QPushButton::clicked, &panel, [&]() {
        if (isBusy || !open.mesh) {
            return;
        }
        const scan::FindOptions options{error->value(), smallest->value() * smallest->value()};
        if (auto found = divide(tr("Finding the regions of the scan…"),
                                [&](const scan::Progress& progress) { return open.mesh->Find(options, progress); })) {
            change(std::move(*found), {});
        }
    });
    connect(join, &QPushButton::clicked, &panel, [&]() {
        if (const auto rows = chosen(); rows.size() > 1 && !isBusy) {
            change(open.mesh->Join(open.regions, rows), {rows.front()});
        }
    });
    connect(split, &QPushButton::clicked, &panel, [&]() {
        const auto rows = chosen();
        if (rows.size() != 1 || isBusy) {
            return;
        }
        if (auto parts = divide(tr("Looking for smaller regions…"),
                                [&](const scan::Progress& progress) { return open.mesh->Split(open.regions, rows.front(), progress); })) {
            if (parts->regions.size() == open.regions.regions.size()) {
                panel.SetMessage(tr("There are no smaller regions in it. Use Paints to divide it by hand."));
                return;
            }
            change(std::move(*parts), {});
        }
    });
    connect(kind, &QComboBox::activated, &panel, [&](int index) {
        const auto rows = chosen();
        if (rows.size() != 1 || isBusy) {
            return;
        }
        const auto wanted = index > static_cast<int>(RegionKind::Ring) ? std::nullopt : std::optional(static_cast<RegionKind>(index));
        auto treated = open.mesh->Treat(open.regions, rows.front(), wanted);
        const bool fits = !wanted || treated.regions[static_cast<std::size_t>(rows.front())].shape.kind == *wanted;
        panel.SetMessage(fits ? QString() : tr("This shape does not fit the region."));
        if (fits) {
            change(std::move(treated), rows);
        } else {
            refresh();
        }
    });
    connect(back, &QPushButton::clicked, &panel, [&]() {
        if (!before.empty() && !isBusy) {
            open.regions = std::move(before.back());
            before.pop_back();
            fill({});
        }
    });
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::PlaceClicked, &panel, [&](double x, double y) {
            const auto at = open.HasRegions() && !isBusy ? viewport_->SurfacePoint(x, y) : std::nullopt;
            if (!at) {
                return;
            }
            const auto rows = chosen();
            if (clicks->currentIndex() == 1) {
                const int to = rows.size() == 1 ? rows.front() : -1;
                auto painted = open.mesh->Paint(open.regions, *at, brush->value(), to);
                // The next click goes on with the same region, wherever it is now.
                const int now = painted.of[static_cast<std::size_t>(open.mesh->TriangleAt(*at))];
                change(std::move(painted), {now});
                return;
            }
            const int region = open.regions.of[static_cast<std::size_t>(open.mesh->TriangleAt(*at))];
            list->setCurrentRow(region, QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier) ? QItemSelectionModel::Toggle
                                                                                                          : QItemSelectionModel::ClearAndSelect);
            refresh();
        });
    }
    panel.SetCheck([&]() { return open.HasRegions() ? QString() : tr("Click Find Regions first."); });
    follow();
    const bool isAccepted = panel.Run();
    if (viewport_) {
        viewport_->SetPlaceClicks(false);
        viewport_->SetPainting(std::nullopt);
    }
    ResetPicking();
    if (isAccepted && isChanged) {
        Report(document::StoreScanRegions(session_, open.ToStore()), tr("Regions: %1").arg(open.regions.regions.size()));
    }
}

void DesktopWorkspace::OnPlaceScan() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Place Scan");
    ParameterDialog panel(title, this);
    auto* body = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select a mesh"), OnlyBody(session_, selection_.bodyId, true));
    auto* clicks = panel.AddChoice(QStringLiteral("clicks"), tr("A click on the scan sets:"), {tr("The flat side"), tr("The direction"), tr("The center")});
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    auto* side = panel.AddChoice(QStringLiteral("side"), tr("The flat side is the:"), {tr("Bottom"), tr("Top"), tr("Front"), tr("Back"), tr("Left"), tr("Right")});
    auto* turn = panel.AddChoice(QStringLiteral("turn"), tr("Turn it by:"), {tr("0°"), tr("90°"), tr("180°"), tr("270°")});
    auto* clear = panel.AddButton(QStringLiteral("startOver"), tr("Start Over"));

    OpenScan open;
    std::array<int, 3> picked{-1, -1, -1}; // The flat side, the direction and the center
    bool isBusy = false;
    static constexpr std::array<Color, 3> kColors{{{250, 208, 40}, {214, 52, 52}, {40, 190, 70}}};

    const auto shapeOf = [&](std::size_t i) {
        return picked[i] < 0 ? std::nullopt : std::optional(open.regions.regions[static_cast<std::size_t>(picked[i])].shape);
    };
    const auto motion = [&]() {
        scan::Placing placing;
        const auto flat = shapeOf(0);
        if (!flat) {
            return scan::Result<scan::Motion>::Failure("Click a flat region of the scan that shows where the bottom is");
        }
        placing.flat = *flat;
        placing.side = static_cast<scan::Side>(side->currentIndex());
        placing.square = shapeOf(1);
        placing.quarterTurns = turn->currentIndex();
        placing.center = shapeOf(2);
        return scan::MotionTo(placing, open.mesh->Points());
    };
    const auto refresh = [&]() {
        TakeClicks(viewport_, open.HasRegions());
        const std::array names{tr("Flat side"), tr("Direction"), tr("Center")};
        const std::array none{tr("click one"), tr("as it is"), tr("the middle of the scan")};
        QStringList lines;
        for (std::size_t i = 0; i < picked.size(); ++i) {
            lines << Legend(kColors[i], tr("%1: %2").arg(names[i], picked[i] < 0 ? none[i]
                                                                             : Describe(open.regions.regions[static_cast<std::size_t>(picked[i])], Unit())));
        }
        note->setText(open.mesh ? lines.join(QStringLiteral("<br>")) : open.problem);
        const auto result = open.mesh ? motion() : scan::Result<scan::Motion>::Failure({});
        panel.SetMessage(picked[0] >= 0 && !result ? QString::fromStdString(result.error) : QString());
        if (!viewport_) {
            return;
        }
        if (!open.HasRegions()) {
            viewport_->SetPainting(std::nullopt);
            return;
        }
        auto painting = Surface(*open.mesh);
        const auto colors = ColorsOf(open.regions);
        painting.colors.reserve(open.regions.of.size());
        for (const int region : open.regions.of) {
            // Pale, so that what was clicked stands out
            Color color = colors[static_cast<std::size_t>(region)];
            for (auto& part : color) {
                part = static_cast<std::uint8_t>(150 + part * 2 / 5);
            }
            for (std::size_t i = picked.size(); i-- > 0;) {
                color = picked[i] == region ? kColors[i] : color;
            }
            painting.colors.push_back(color);
        }
        viewport_->SetPainting(painting);
    };
    const auto follow = [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        const std::string last = open.id;
        Follow(open, session_, *body, this, title);
        if (open.id != last) {
            picked = {-1, -1, -1};
            clicks->setCurrentIndex(0);
        }
        if (open.mesh && !open.HasRegions()) {
            if (!scan::CanFindRegions()) {
                open.problem = tr("This version cannot find the sides of a scan. It was built without the CGAL library.");
                open.mesh.reset();
            } else {
                auto found = scan::Result<scan::Regions>::Failure({});
                const bool isDone = Work(this, title, tr("Finding the regions of the scan…"), open.mesh->Corners().size(), [&](const std::atomic<bool>& stop) {
                    found = open.mesh->Find({}, [&stop](double) { return !stop; });
                });
                if (isDone && found) {
                    open.regions = std::move(found.value);
                } else {
                    open.problem = isDone ? QString::fromStdString(found.error) : tr("Cancelled. Pick the scan again to go on.");
                    open.mesh.reset();
                }
            }
        }
        isBusy = false;
        refresh();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, follow);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    connect(body->button, &QToolButton::clicked, &panel, [this]() { TakeClicks(viewport_, false); });
    connect(clear, &QPushButton::clicked, &panel, [&]() {
        picked = {-1, -1, -1};
        clicks->setCurrentIndex(0);
        refresh();
    });
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::PlaceClicked, &panel, [&](double x, double y) {
            const auto at = open.HasRegions() && !isBusy ? viewport_->SurfacePoint(x, y) : std::nullopt;
            if (!at) {
                return;
            }
            const int region = open.regions.of[static_cast<std::size_t>(open.mesh->TriangleAt(*at))];
            const auto kind = open.regions.regions[static_cast<std::size_t>(region)].shape.kind;
            const auto which = static_cast<std::size_t>(clicks->currentIndex());
            const bool isRound = kind != RegionKind::Free && kind != RegionKind::Plane;
            const bool fits = which == 0 ? kind == RegionKind::Plane : which == 1 ? kind != RegionKind::Free && kind != RegionKind::Ball : isRound;
            if (!fits) {
                panel.SetMessage(which == 0   ? tr("This region is not flat. Click a flat one.")
                                 : which == 1 ? tr("Click a flat region, or one with an axis, for the direction.")
                                              : tr("Click a round region, such as a hole, for the center."));
                return;
            }
            picked[which] = region;
            if (which < 2) {
                const QSignalBlocker quiet(clicks);
                clicks->setCurrentIndex(static_cast<int>(which) + 1);
            }
            refresh();
        });
    }
    panel.SetCheck([&]() {
        if (!open.mesh) {
            return open.problem.isEmpty() ? tr("Select a mesh") : open.problem;
        }
        const auto result = motion();
        return result ? QString() : QString::fromStdString(result.error);
    });
    follow();
    const bool isAccepted = panel.Run();
    if (viewport_) {
        viewport_->SetPlaceClicks(false);
        viewport_->SetPainting(std::nullopt);
    }
    ResetPicking();
    const auto result = isAccepted && open.mesh ? motion() : scan::Result<scan::Motion>::Failure({});
    if (!result) {
        return;
    }
    document::FeatureNode move;
    move.type = document::FeatureType::MoveBody;
    move.name = "Place Scan";
    move.targetBodyId = open.id;
    move.direction = result.value.axis;
    move.parameters = {{document::param::kFreeAxis, 1.0},
                       {document::param::kAngleDeg, result.value.angleDeg},
                       {document::param::kDx, result.value.shift.x},
                       {document::param::kDy, result.value.shift.y},
                       {document::param::kDz, result.value.shift.z}};
    const auto changed = session_.Copy(); // The regions and the move are one undo step.
    if (open.stored.of.empty()) {
        static_cast<void>(document::StoreScanRegions(*changed, open.ToStore()));
    }
    const auto made = changed->AddFeature(move);
    if (Report(made.ok ? session_.Adopt("Place Scan", *changed) : made, tr("Placed the scan.")) && viewport_) {
        viewport_->FitAll();
    }
}

void DesktopWorkspace::OnScanDeviation() {
    if (!RequireBodies()) {
        return;
    }
    const QString title = tr("Scan Deviation");
    ParameterDialog panel(title, this);
    const std::string scanned = OnlyBody(session_, selection_.bodyId, true);
    auto* scanBody = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select the mesh of the scan"), scanned);
    auto* modelBody = AddBody(panel, QStringLiteral("modelBody"), tr("Model:"), tr("Select the model to compare"), OnlyBody(session_, selection_.bodyId, false));
    auto* tolerance = panel.AddLength(QStringLiteral("tolerance"), tr("Tolerance:"), 0.1, 0.0, 1000.0);
    auto* full = panel.AddLength(QStringLiteral("full"), tr("Full color at:"), 0.5, 0.0001, 10000.0);
    auto* farthest = panel.AddLength(QStringLiteral("farthest"), tr("Leave out what is farther than:"), 5.0, 0.001, 100000.0);
    farthest->setToolTip(tr("Such as a table that was scanned with the part"));
    auto* shown = panel.AddCheck(QStringLiteral("showModel"), tr("Show the model too"), false);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    panel.OnlyClose();

    std::pair<std::string, std::string> compared; // The bodies that `distances` belongs to
    std::vector<double> distances;
    kernel::Triangles mesh;
    QString problem;
    double reach = 0.0; // Up to where the distances are known
    bool isBusy = false;

    const auto measure = [&]() {
        const auto scanShape = session_.GetBodyShape(scanBody->BodyId());
        const auto modelShape = session_.GetBodyShape(modelBody->BodyId());
        if (!scanShape || !kernel::IsMesh(scanShape.value)) {
            problem = tr("%1 is not a mesh. Pick the scan first.").arg(QString::fromStdString(scanBody->BodyId()));
            return;
        }
        if (!modelShape) {
            problem = QString::fromStdString(modelShape.error);
            return;
        }
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(modelShape.value);
        const double size = box ? std::max({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()}) : 100.0;
        reach = std::max(farthest->value(), 0.1 * size);
        mesh = kernel::TrianglesOf(scanShape.value);
        auto found = kernel::Result<std::vector<double>>::Failure({});
        const bool isDone = Work(this, title, tr("Comparing the scan with the model…"), mesh.corners.size(), [&](const std::atomic<bool>&) {
            // So fine that the facets do not show up as deviations
            const auto model = kernel::MeshFromShape(modelShape.value, std::clamp(2.0e-5 * size, 1.0e-3, 0.05));
            found = model ? scan::DistancesTo(mesh.points, model.value, reach) : kernel::Result<std::vector<double>>::Failure(model.error);
        });
        if (isDone && found) {
            distances = std::move(found.value);
        } else {
            problem = isDone ? QString::fromStdString(found.error) : tr("Cancelled. Pick the scan again to go on.");
        }
    };
    const auto show = [&]() {
        if (isBusy) {
            return;
        }
        const std::pair now{scanBody->BodyId(), modelBody->BodyId()};
        const bool hasBoth = !now.first.empty() && !now.second.empty();
        if (now != compared || (hasBoth && !distances.empty() && farthest->value() > reach)) {
            isBusy = true;
            compared = now;
            distances.clear();
            problem.clear();
            if (hasBoth && now.first == now.second) {
                problem = tr("Pick two different bodies.");
            } else if (hasBoth) {
                measure();
            }
            isBusy = false;
        }
        panel.SetMessage(problem);
        note->setVisible(!distances.empty());
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
            std::vector<std::string> hidden(hiddenBodies_.begin(), hiddenBodies_.end());
            if (!distances.empty() && !shown->isChecked()) {
                hidden.push_back(now.second); // It would cover the colors where the scan is inside of it.
            }
            viewport_->SetHiddenBodies(hidden);
        }
        if (distances.empty()) {
            return;
        }
        static constexpr Color kNearlyOut{240, 214, 70}, kOut{214, 52, 52}, kNearlyIn{90, 200, 220}, kIn{40, 70, 200};
        const double good = tolerance->value();
        const double most = std::max(full->value(), good + 1.0e-6);
        const auto colorOf = [&](double d) {
            if (!(std::abs(d) <= farthest->value())) {
                return kLeftOut;
            }
            if (std::abs(d) <= good) {
                return kGood;
            }
            const double t = std::min(1.0, (std::abs(d) - good) / (most - good));
            const Color &from = d > 0.0 ? kNearlyOut : kNearlyIn, &to = d > 0.0 ? kOut : kIn;
            Color color{};
            for (std::size_t i = 0; i < color.size(); ++i) {
                color[i] = static_cast<std::uint8_t>(from[i] + t * (to[i] - from[i]));
            }
            return color;
        };
        if (viewport_) {
            viewport::Painting painting;
            for (const auto& p : mesh.points) {
                painting.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
            }
            painting.triangles = mesh.corners;
            for (const double d : distances) {
                painting.pointColors.push_back(colorOf(d));
            }
            viewport_->SetPainting(painting);
            QTimer::singleShot(0, viewport_, [view = viewport_]() { // The color of a selected scan would hide the others.
                const QSignalBlocker quiet(view);
                view->ClearSelection();
            });
        }
        const auto found = scan::Summarize(distances, good, farthest->value());
        const auto length = [this](double mm) { return viewport::LengthText(mm, Unit(), 3); };
        if (found.compared == 0) {
            note->setText(tr("No point of the scan is near the model. Move the scan to where the model is, such as with Place Scan."));
            return;
        }
        const auto leftOut = 1.0 - static_cast<double>(found.compared) / static_cast<double>(distances.size());
        QStringList lines{Legend(kGood, tr("Within the tolerance: %1").arg(Percent(found.within))),
                          Legend(kOut, tr("The scan is outside of the model, at most by %1").arg(length(std::max(0.0, found.highest)))),
                          Legend(kIn, tr("The scan is inside of the model, at most by %1").arg(length(std::max(0.0, -found.lowest)))),
                          tr("Usual distance: %1, average: %2").arg(length(found.usual), length(found.mean)).toHtmlEscaped()};
        if (leftOut > 0.0) {
            lines << Legend(kLeftOut, tr("Left out: %1").arg(Percent(leftOut)));
        }
        note->setText(lines.join(QStringLiteral("<br>")));
    };
    RunCheck(panel, show);
    ShowHiddenBodies();
}

} // namespace spark3d::ui::desktop
