#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "harness_sheets.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "sheet_painter.hpp"
#include "sign_form.hpp"
#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <set>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::StandardView;
using drawing::ToleranceKind;
using drawing::View;
using drawing::ViewKind;

namespace {

constexpr StandardView kSides[] = {StandardView::Front, StandardView::Back, StandardView::Left, StandardView::Right,
                                   StandardView::Top, StandardView::Bottom, StandardView::Isometric};
constexpr int kIsometric = 6; // In kSides
/// drawing::Arrangement::id of the exploded view of a part or an assembly. A presentation uses the
/// IDs of its views.
constexpr int kExplodedParts = 1;

/// A list of what DrawingArrangements returns, with `chosen` selected.
QComboBox* AddArrangement(ParameterDialog& panel, const std::vector<std::pair<QString, int>>& choices, int chosen) {
    QStringList names;
    int index = 0;
    for (const auto& [name, id] : choices) {
        if (id == chosen) {
            index = static_cast<int>(names.size());
        }
        names << name;
    }
    auto* choice = panel.AddChoice(QStringLiteral("arrangement"), DesktopWorkspace::tr("Parts:"), names);
    choice->setCurrentIndex(index);
    return choice;
}

/// Whether this is a standard part that drawing standards do not cut along its length.
bool StaysWhole(const std::string& file) {
    using generators::LibraryGroup;
    const auto item = generators::ReadLibraryKey(file);
    const auto* family = item ? generators::FindLibraryFamily(item->family) : nullptr;
    if (!family) {
        return false;
    }
    const auto group = family->group;
    return group == LibraryGroup::Bolts || group == LibraryGroup::SetScrews || group == LibraryGroup::Nuts || group == LibraryGroup::Washers ||
           group == LibraryGroup::Pins || group == LibraryGroup::Rivets;
}

/// Gives the bodies the threads that are noted on their round faces.
void AddThreads(const document::ICommandSession& session, std::vector<drawing::ModelBody>& bodies) {
    const auto threads = document::NotedThreads(session);
    for (auto& body : bodies) {
        const auto found = threads.find(body.id);
        if (found == threads.end()) {
            continue;
        }
        for (const auto& thread : found->second) {
            body.threads.push_back({thread.face, thread.pitch, thread.length, thread.unified, thread.leftHanded, thread.tolerance, thread.fromFarEnd, thread.depth, thread.isCut});
        }
    }
}

/// A curve of a flat pattern, as a drawing keeps it.
drawing::Curve CurveOf(const kernel::ProfileCurve& curve) {
    const auto angle = [&](const kernel::Vec2& p) { return std::atan2(p.v - curve.points[0].v, p.u - curve.points[0].u); };
    constexpr double kTurn = 2.0 * std::numbers::pi;
    switch (curve.kind) {
    case kernel::SketchCurveKind::Line:
        return drawing::Line(curve.points[0], curve.points[1]);
    case kernel::SketchCurveKind::Circle:
        return drawing::Arc(curve.points[0], curve.radius, 0.0, kTurn);
    case kernel::SketchCurveKind::Arc: {
        const double start = angle(curve.points[1]);
        double sweep = std::fmod(angle(curve.points[2]) - start + 2.0 * kTurn, kTurn);
        if (sweep < 1.0e-9) {
            sweep = kTurn;
        }
        return drawing::Arc(curve.points[0], std::hypot(curve.points[1].u - curve.points[0].u, curve.points[1].v - curve.points[0].v), start, sweep);
    }
    default:
        break;
    }
    drawing::Curve line;
    line.kind = drawing::Curve::Kind::Polyline;
    line.points = kernel::SampleCurve(curve);
    return line;
}

QStringList SideNames() {
    return {DesktopWorkspace::tr("Front"), DesktopWorkspace::tr("Back"), DesktopWorkspace::tr("Left"), DesktopWorkspace::tr("Right"),
            DesktopWorkspace::tr("Top"), DesktopWorkspace::tr("Bottom"), DesktopWorkspace::tr("Isometric")};
}

/// Shows the side of the model that a frame looks at, or an entry of its own when it is turned.
void ShowSide(QComboBox& side, const drawing::Frame& frame) {
    const QSignalBlocker quiet(side);
    const auto distance = [](const kernel::Vec3& a, const kernel::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); };
    const int sides = static_cast<int>(std::size(kSides));
    for (int i = 0; i < sides; ++i) {
        const auto usual = drawing::FrameOf(kSides[i]);
        if (distance(usual.right, frame.right) + distance(usual.up, frame.up) < 1.0e-6) {
            side.setCurrentIndex(i);
            return;
        }
    }
    if (side.count() == sides) {
        side.addItem(DesktopWorkspace::tr("Turned"));
    }
    side.setCurrentIndex(sides);
}

QString PlacingHelp() {
    return DesktopWorkspace::tr("Drag the view to move it. Turn it with the cube. Click beside it to add a view from that side, "
                                "or in a corner for an isometric one.");
}

/// Adds the views that the user has clicked beside a base view, and with `withNext` the one under the mouse.
void PlaceBeside(Drawing& drawing, Sheet& sheet, const drawing::Model& model, int base, const DrawingCanvas::Placing& placing, bool withNext,
                 std::vector<int>& added) {
    auto others = placing.others;
    if (withNext && placing.next) {
        others.push_back(*placing.next);
    }
    for (const auto& other : others) {
        const View view = drawing::ProjectedFrom(*drawing::FindView(std::as_const(sheet), base), other.placement);
        added.push_back(drawing::PlaceView(drawing, sheet, model, view, other.at));
    }
}

/// The middle of a view, for ChangeInPlace.
drawing::CenterOf Centers(const drawing::Model& model) {
    return [&model](const Sheet& sheet, const View& view) { return model.Geometry(sheet, view)->Center(); };
}

} // namespace

/// Shows a window until no view is being worked out. False when the user cancels.
bool WaitForViews(const drawing::Model& model, QWidget* parent) {
    if (model.Waiting() == 0) {
        return true;
    }
    QProgressDialog progress(DesktopWorkspace::tr("Drawing the views…"), DesktopWorkspace::tr("Cancel"), 0, 0, parent);
    progress.setObjectName(QStringLiteral("drawingViewsProgress"));
    progress.setWindowTitle(DesktopWorkspace::tr("Drawing"));
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (progress.wasCanceled() || model.Waiting() == 0) {
            loop.quit();
        }
    });
    poll.start(50);
    progress.show();
    loop.exec();
    return !progress.wasCanceled();
}

bool DesktopWorkspace::WaitUntilDrawn() {
    const auto& model = drawingCanvas_->CurrentModel();
    const auto& sheet = drawingCanvas_->CurrentSheet();
    const auto isDrawn = [&]() {
        return std::none_of(sheet.views.begin(), sheet.views.end(), [&](const View& view) { return model.Geometry(sheet, view)->pending; });
    };
    while (!isDrawn()) {
        if (model.IsStopped()) {
            Refuse(tr("Some views are not finished. Click Continue above the sheet first."));
            return false;
        }
        if (!WaitForViews(model, this)) {
            return false;
        }
    }
    return true;
}

// --- Showing the sheet ---

void DesktopWorkspace::ShowDrawing(bool show) {
    if (show == drawingShown_) {
        return;
    }
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    if (show && !drawingPage_) {
        drawingPage_ = new QWidget(viewportHost_);
        auto* column = new QVBoxLayout(drawingPage_);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        drawingCanvas_ = new DrawingCanvas(drawing_, drawingPage_);
        column->addWidget(drawingCanvas_, 1);
        sheetTabs_ = new QTabBar(drawingPage_);
        sheetTabs_->setObjectName(QStringLiteral("sheetTabs"));
        sheetTabs_->setShape(QTabBar::RoundedSouth);
        sheetTabs_->setExpanding(false);
        sheetTabs_->setDrawBase(false);
        sheetTabs_->setFocusPolicy(Qt::NoFocus);
        sheetTabs_->setContextMenuPolicy(Qt::CustomContextMenu);
        column->addWidget(sheetTabs_);
        viewportLayout_->addWidget(drawingPage_);

        connect(sheetTabs_, &QTabBar::currentChanged, this, [this](int index) {
            if (auto* panel = ParameterDialog::Current()) {
                panel->reject(); // It works on the sheet that was shown before.
            }
            drawingCanvas_->ShowSheet(index);
            RefreshDrawingBrowser();
        });
        connect(sheetTabs_, &QTabBar::tabBarDoubleClicked, this,
                [this](int) { ParameterDialog::RunCommand(this, [this]() { OnEditSheet(); }); });
        connect(sheetTabs_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
            if (const int index = sheetTabs_->tabAt(at); index >= 0) {
                sheetTabs_->setCurrentIndex(index);
                QMenu menu;
                menu.addAction(tr("Edit Sheet..."), this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnEditSheet(); }); });
                menu.addAction(tr("Delete Sheet"), this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnDeleteSheet(); }); })
                    ->setEnabled(drawing_.Get().sheets.size() > 1);
                menu.exec(sheetTabs_->mapToGlobal(at));
            }
        });
        connect(drawingCanvas_, &DrawingCanvas::Changed, this, [this]() {
            ClearError();
            UpdateSheetTabs();
            UpdateDocumentTitle();
        });
        connect(drawingCanvas_, &DrawingCanvas::ToolChanged, this, &DesktopWorkspace::MarkInDrawingBrowser);
        connect(drawingCanvas_, &DrawingCanvas::ToolChanged, this, &DesktopWorkspace::UpdateDrawingButtons);
        connect(drawingCanvas_, &DrawingCanvas::Message, this, &DesktopWorkspace::StatusMessage);
        connect(drawingCanvas_, &DrawingCanvas::EditRequested, this, &DesktopWorkspace::OnEditDrawingItem);
        connect(drawingCanvas_, &DrawingCanvas::NotePlaced, this, [this](const drawing::Note& note) {
            ParameterDialog::RunCommand(this, [this, note]() { EditDrawingNote(note); });
        });
        connect(drawingCanvas_, &DrawingCanvas::SymbolPlaced, this, [this](const drawing::Symbol& symbol) {
            ParameterDialog::RunCommand(this, [this, symbol]() { EditDrawingSymbol(symbol); });
        });
        connect(drawingCanvas_, &DrawingCanvas::SymbolFramed, this, [this](const kernel::Vec2& corner, const kernel::Vec2& other) {
            ParameterDialog::RunCommand(this, [this, corner, other]() { MakeOwnSymbol(drawing::ShapeFrom(drawingCanvas_->CurrentSheet(), corner, other, drawing_.Get().styles)); });
        });
        connect(drawingCanvas_, &DrawingCanvas::BreakOutDrawn, this, [this](int view, const drawing::BreakOut& breakOut) {
            ParameterDialog::RunCommand(this, [this, view, breakOut]() {
                if (const auto* opened = drawing::FindView(drawingCanvas_->CurrentSheet(), view)) {
                    EditBreakOut(view, opened->breakOuts.size(), breakOut);
                }
            });
        });
        connect(drawingCanvas_, &DrawingCanvas::MenuRequested, this, &DesktopWorkspace::ShowDrawingMenu);
        connect(drawingCanvas_, &DrawingCanvas::ToolMenuRequested, this, &DesktopWorkspace::ShowDrawingToolMenu);
        connect(drawingCanvas_, &DrawingCanvas::OverlayWanted, this, [this](int view) {
            ParameterDialog::RunCommand(this, [this, view]() { OnOverlayView(view); });
        });
        connect(drawingCanvas_, &DrawingCanvas::Changed, this, &DesktopWorkspace::SheetStateChanged);
        connect(drawingCanvas_, &DrawingCanvas::ToolChanged, this, &DesktopWorkspace::SheetStateChanged);
        connect(drawingCanvas_, &DrawingCanvas::Redrawn, this, &DesktopWorkspace::SheetRedrawn);
        if (byTouch_) {
            PlaceDrawingCanvas();
        }
    }
    drawingShown_ = show;
    ShowDrawingTabs();
    if (drawingPage_) {
        drawingPage_->setVisible(show);
    }
    if (viewport_ && viewport_->parentWidget() == viewportHost_) {
        viewport_->setVisible(!show);
    }
    ShowViewCube();
    navBar_->setVisible(!show);
    miniToolbar_->hide();
    for (auto* action : modelShortcuts_) {
        action->setEnabled(!show && !inSketch_);
    }
    for (auto* action : drawingShortcuts_) {
        action->setEnabled(show);
    }
    if (show) {
        viewportHost_->setFocusProxy(drawingCanvas_);
        RefreshDrawing();
        drawingCanvas_->setFocus();
    } else {
        if (viewport_ && viewport_->parentWidget() == viewportHost_) {
            viewportHost_->setFocusProxy(viewport_);
        }
        drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    }
    UpdateDrawingButtons();
    PositionOverlays();
    emit SheetStateChanged();
}

void DesktopWorkspace::PlaceDrawingCanvas() {
    if (!drawingCanvas_) {
        return;
    }
    // PaintPage gives the canvas the size of the tablet's view, so no layout may change it.
    auto* column = qobject_cast<QVBoxLayout*>(drawingPage_->layout());
    column->removeWidget(drawingCanvas_);
    if (!byTouch_) {
        column->insertWidget(0, drawingCanvas_, 1);
    }
    drawingCanvas_->SetByTouch(byTouch_);
    drawingCanvas_->SetReach(PointerReach());
}

void DesktopWorkspace::LeaveDrawing() {
    if (drawingShown_ || renderShown_ || pdmShown_) {
        GoToTab(FirstTab());
    }
}

std::shared_ptr<const drawing::Model> DesktopWorkspace::DrawingModel() {
    if (drawingFile_) {
        UpdateDrawnModels();
        return drawingFile_->all;
    }
    // The views of a presentation are part of the session.
    const QString exploded = presentation_ ? QString() : exploded_.ToText();
    if (drawingModel_ && drawingModelId_ == session_.ContentId() && drawingHasPartColors_ == partColors_ && drawingExploded_ == exploded) {
        return drawingModel_;
    }
    auto model = MakeDrawingModel(0);
    drawingModel_ = std::move(model);
    drawingModelId_ = session_.ContentId();
    drawingHasPartColors_ = partColors_;
    drawingExploded_ = exploded;
    return drawingModel_;
}

std::shared_ptr<drawing::Model> DesktopWorkspace::MakeDrawingModel(int source) {
    std::map<std::string, std::array<double, 3>> colors;
    if (partColors_) {
        for (const auto& look : PartColors()) {
            if (look.color) {
                colors[look.bodyId] = *look.color;
            }
        }
    }
    std::vector<drawing::ModelBody> bodies;
    const auto features = session_.ListFeatures();
    for (const auto& body : session_.ListBodies()) {
        auto shape = session_.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        drawing::ModelBody part{body.id, std::move(shape.value), {}};
        for (const auto& edge : session_.ListEdges(body.id)) {
            const auto index = static_cast<std::size_t>(std::max(0, edge.currentIndex));
            if (index >= part.edgeIds.size()) {
                part.edgeIds.resize(index + 1);
            }
            part.edgeIds[index] = edge.id;
        }
        if (const auto color = colors.find(body.id); color != colors.end()) {
            part.color = color->second;
        }
        const auto placed = document::ComponentOfBody(features, body.id);
        part.staysWhole = placed.component && StaysWhole(placed.component->componentFile);
        bodies.push_back(std::move(part));
    }
    AddThreads(session_, bodies);
    std::vector<drawing::Arrangement> arrangements;
    const auto add = [&](int id, double spacing, const std::map<std::string, kernel::Vec3>& moved) -> drawing::Arrangement& {
        auto& arrangement = arrangements.emplace_back();
        arrangement.id = id;
        for (const auto& shift : ExplodedShifts(spacing, moved)) {
            arrangement.moved[shift.bodyId] = shift.motion.origin;
        }
        return arrangement;
    };
    if (presentation_) {
        for (const auto& view : PresentedViews().views) {
            auto& arrangement = add(view.id, view.spacing, view.moved);
            arrangement.hidden = {view.hidden.begin(), view.hidden.end()};
            arrangement.trails = view.trails;
        }
    } else {
        add(kExplodedParts, exploded_.spacing, exploded_.moved);
    }
    auto flats = FlatSheets();
    drawing::SetSource(source, bodies, arrangements, flats);
    auto model = std::make_shared<drawing::Model>(std::move(bodies), ShownAnnotations(), std::move(arrangements), std::move(flats));
    model->SetDimensions(mbd::ModelDimensions(session_));
    model->SetPoser(PoserFor(source));
    model->WorkInBackground(); // Large models take a while, and the window must not freeze meanwhile.
    return model;
}

std::vector<drawing::FlatSheet> DesktopWorkspace::FlatSheets() const {
    std::vector<drawing::FlatSheet> sheets;
    const auto features = session_.ListFeatures();
    for (const auto& body : session_.ListBodies()) {
        if (!document::FindSheetMetalRule(features, body.id)) {
            continue;
        }
        const auto pattern = document::FlatPatternOf(session_, body.id);
        if (!pattern) {
            continue; // It has a shape that cannot be unfolded.
        }
        drawing::FlatSheet sheet;
        sheet.body = body.id;
        for (const auto& curve : pattern.value.outline) {
            sheet.outline.push_back(CurveOf(curve));
        }
        for (const auto& curve : pattern.value.forms) {
            sheet.forms.push_back(CurveOf(curve));
        }
        for (const auto& bend : pattern.value.bends) {
            sheet.bends.push_back({bend.id, bend.angleDeg, bend.radiusMm, bend.up, bend.kFactor, bend.bendAllowanceMm, bend.lines});
        }
        for (const auto& [punch, places] : pattern.value.punches) {
            using Kind = drawing::FlatPunch::Kind;
            static constexpr Kind kKinds[] = {Kind::Round, Kind::Rectangle, Kind::Slot, Kind::Dimple, Kind::Outline};
            sheet.punches.push_back({punch.id, kKinds[static_cast<std::size_t>(punch.kind)], punch.lengthMm, punch.widthMm, punch.heightMm, punch.up, punch.reachMm, places});
        }
        sheets.push_back(std::move(sheet));
    }
    return sheets;
}

std::size_t DesktopWorkspace::CountOfBodies(int source) const {
    if (!drawingFile_) {
        return session_.ListBodies().size();
    }
    const auto drawn = drawingFile_->models.find(source);
    return drawn == drawingFile_->models.end() ? 0 : drawn->second.bodies.size();
}

int DesktopWorkspace::ArrangementToStart(int source) const {
    if (!drawingFile_) {
        return presentation_ ? presentation_->shown : 0;
    }
    const auto drawn = drawingFile_->models.find(source);
    return drawn == drawingFile_->models.end() ? 0 : drawn->second.shown;
}

std::vector<std::pair<QString, int>> DesktopWorkspace::DrawingArrangements(int source) const {
    if (drawingFile_) {
        const auto drawn = drawingFile_->models.find(source);
        // A model that is gone has none, and its views keep what they had.
        return drawn == drawingFile_->models.end() || drawn->second.arrangements.empty() ? std::vector<std::pair<QString, int>>{{tr("Together"), 0}} : drawn->second.arrangements;
    }
    std::vector<std::pair<QString, int>> choices;
    if (presentation_) {
        for (const auto& view : PresentedViews().views) {
            choices.emplace_back(QString::fromStdString(view.name), view.id);
        }
    } else {
        choices.emplace_back(tr("Together"), 0);
        choices.emplace_back(tr("Exploded View"), kExplodedParts);
    }
    return choices;
}

drawing::DocumentInfo DesktopWorkspace::DrawingInfo() const {
    if (drawingFile_) {
        return DrawingFileInfo();
    }
    // The document does not know who drew it, and the program must not guess.
    drawing::DocumentInfo info{documentName_.toStdString(), activeMaterial_.name,
                               QDate::currentDate().toString(Qt::ISODate).toStdString()};
    const auto settings = document::ReadBomSettings(session_);
    for (const auto& row : document::BomRows(PartLines(), settings, document::BomView::Structured)) {
        const auto& line = row.line;
        auto& part = info.parts.emplace_back(drawing::Part{line.bodies, PartNumberOf(line).toStdString(), PartNameOf(line).toStdString(), line.material, line.count, row.item});
        part.values = {{"description", line.description}, {"revision", line.revision}, {"configuration", line.configuration}, {"mass", MassText(line.massKg)}, {"totalMass", MassText(line.massKg * line.count)}};
        for (const auto& [name, text] : line.properties) {
            part.values[std::string(drawing::kPropertyColumn) + QString::fromStdString(name).toUpper().toStdString()] = text;
        }
    }
    info.versions = VersionRows();
    info.density = activeMaterial_.density;
    info.unit = document::MillimetersIn(Unit());
    if (const auto annotations = mbd::Parse(session_.Record(mbd::kAnnotationsRecord))) {
        info.tolerances = mbd::GeneralNote(annotations.value, info.unit);
    }
    info.harnesses = HarnessSheetsOf(session_);
    for (const auto& [name, text] : document::PropertiesOf(session_)) {
        info.properties[QString::fromStdString(name).toUpper().toStdString()] = text;
    }
    return info;
}

void DesktopWorkspace::RefreshDrawing() {
    if (!drawingShown_) {
        return;
    }
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject(); // It shows a preview of the drawing as it was.
    }
    drawingCanvas_->SetModel(DrawingModel(), DrawingInfo());
}

void DesktopWorkspace::UpdateSheetTabs() {
    const QSignalBlocker quiet(sheetTabs_);
    const auto& sheets = drawing_.Get().sheets;
    while (sheetTabs_->count() > static_cast<int>(sheets.size())) {
        sheetTabs_->removeTab(sheetTabs_->count() - 1);
    }
    for (int i = 0; i < static_cast<int>(sheets.size()); ++i) {
        QString name = QString::fromStdString(sheets[static_cast<std::size_t>(i)].name);
        name.replace(QLatin1Char('&'), QStringLiteral("&&"));
        if (i < sheetTabs_->count()) {
            sheetTabs_->setTabText(i, name);
        } else {
            sheetTabs_->addTab(name);
        }
    }
    sheetTabs_->setCurrentIndex(drawingCanvas_->SheetIndex());
    RefreshDrawingBrowser();
}

// --- Panels ---

bool DesktopWorkspace::RequireBodiesToDraw() {
    if (drawingFile_) {
        if (DrawnIds().empty() || DrawingModel()->Empty()) {
            Refuse(tr("Put a view on the sheet with Base View first."));
            return false;
        }
        return true;
    }
    if (!RequireBodies()) {
        return false;
    }
    if (DrawingModel()->Empty()) {
        Refuse(tr("A drawing cannot show a mesh. Convert it to a solid first."));
        return false;
    }
    return true;
}

void DesktopWorkspace::OnBaseView() {
    if (!drawingFile_ && !RequireBodiesToDraw()) {
        return;
    }
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    int source = 0;
    std::vector<QString> files;
    if (drawingFile_) {
        files = FilesToDraw();
        if (files.empty()) {
            files.push_back(AskWhatToDraw());
            if (files.front().isEmpty()) {
                return;
            }
        }
        const auto first = DrawnIdOf(files.front());
        if (!first) {
            drawingFile_->latest.clear(); // Otherwise the same file would fail again and again.
            return;
        }
        source = *first;
    }
    const auto model = [this]() -> const drawing::Model& { return drawingCanvas_->CurrentModel(); }; // Another file changes it.
    const auto index = static_cast<std::size_t>(drawingCanvas_->SheetIndex());

    ParameterDialog panel(tr("Base View"), this);
    QComboBox* file = nullptr;
    if (drawingFile_) {
        file = panel.AddChoice(QStringLiteral("file"), tr("File:"), {});
        for (const auto& each : files) {
            file->addItem(QFileInfo(each).completeBaseName(), each);
            file->setItemData(file->count() - 1, QDir::toNativeSeparators(each), Qt::ToolTipRole);
        }
    }
    auto* another = file ? panel.AddButton(QStringLiteral("chooseFile"), tr("Another File...")) : nullptr;
    auto choices = DrawingArrangements(source);
    auto* parts = AddArrangement(panel, choices, ArrangementToStart(source));
    const auto showParts = [&]() { panel.SetShown(parts, choices.size() > 1 && CountOfBodies(source) > 1); };
    showParts();
    auto* side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
    side->setCurrentIndex(presentation_ ? kIsometric : 0);
    auto* scale = AddScale(panel, tr("Automatic"));
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), !presentation_);
    auto* shaded = panel.AddCheck(QStringLiteral("shaded"), tr("Shaded"), false);
    auto* sizes = panel.AddCheck(QStringLiteral("dimensions"), tr("Dimensions"), false);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name of the view:"), {});
    auto* label = panel.AddCheck(QStringLiteral("label"), tr("Name on the sheet"), false);
    panel.AddNote(QStringLiteral("placingHelp"))->setText(PlacingHelp());
    drawing::Frame frame = drawing::FrameOf(kSides[side->currentIndex()]);
    bool isPictorial = side->currentIndex() == kIsometric;

    // Nothing when the scale cannot be read.
    const auto baseFor = [&](const Sheet& sheet) -> std::optional<View> {
        View view;
        view.frame = frame;
        view.pictorial = isPictorial;
        view.hiddenLines = hidden->isChecked();
        view.shaded = shaded->isChecked();
        view.arrangement = choices[static_cast<std::size_t>(std::max(0, parts->currentIndex()))].second;
        view.source = source;
        view.name = name->text().trimmed().toStdString();
        view.showLabel = label->isChecked() && !view.name.empty();
        const auto typed = ScaleOf(scale);
        const bool isAutomatic = scale->currentText() == scale->itemText(0);
        if (!typed && !isAutomatic) {
            return std::nullopt;
        }
        // The first view leaves room for others beside it.
        view.scale = typed          ? *typed
                     : sheet.views.empty() ? drawing::SuggestScale(sheet, model(), view, !isPictorial)
                                           : drawing::MainScale(sheet);
        return view;
    };
    const auto taken = drawing::TakenAreas(drawing_.Get(), index, model(), DrawingInfo());
    const auto build = [&](Drawing& drawing, bool withNext) {
        using Out = kernel::Result<bool>;
        Sheet& sheet = drawing.sheets[index];
        const auto view = baseFor(sheet);
        if (!view) {
            return Out::Failure(ScaleHelp().toStdString());
        }
        if (drawingFile_ && !drawing::FindSource(drawing, source)) {
            drawing.sources.push_back({source, drawingFile_->models.at(source).file.toStdString()});
        }
        const auto& placing = *drawingCanvas_->CurrentPlacing();
        const auto place = [&](Drawing& on, double size, bool next) {
            View sized = *view;
            sized.scale = size;
            std::vector<int> made{drawing::PlaceView(on, on.sheets[index], model(), std::move(sized), placing.base)};
            PlaceBeside(on, on.sheets[index], model(), made.front(), placing, next, made);
            return made;
        };
        const double size = ScaleOf(scale) ? view->scale : drawing::ScaleWithRoom(view->scale, [&](double smaller) {
            Drawing trial = drawing;
            const auto made = place(trial, smaller, false);
            return drawing::HaveRoom(trial.sheets[index], model(), made, taken);
        });
        const auto added = place(drawing, size, withNext);
        if (sizes->isChecked()) {
            drawing::AutoOptions options;
            options.unit = document::MillimetersIn(Unit());
            drawing::DimensionViews(drawing, sheet, added, model(), options);
        }
        return Out::Success(true);
    };
    const auto preview = [&]() {
        Drawing next = drawing_.Get();
        const auto built = build(next, true);
        panel.SetMessage(built ? QString() : QString::fromStdString(built.error));
        drawingCanvas_->SetPreview(built ? std::optional(std::move(next)) : std::nullopt);
    };
    if (file) {
        const auto use = [&](int chosen) {
            const auto id = DrawnIdOf(file->itemData(chosen).toString());
            if (!id) {
                const QSignalBlocker quiet(file); // The one before stays.
                file->setCurrentIndex(std::max(0, file->findData(drawingFile_->models.at(source).file)));
                return;
            }
            source = *id;
            choices = DrawingArrangements(source);
            {
                const QSignalBlocker quiet(parts);
                parts->clear();
                for (const auto& [text, arrangement] : choices) {
                    parts->addItem(text);
                    if (arrangement == ArrangementToStart(source)) {
                        parts->setCurrentIndex(parts->count() - 1);
                    }
                }
            }
            showParts();
            ClearError();
            preview();
        };
        connect(file, &QComboBox::currentIndexChanged, &panel, use);
        connect(another, &QPushButton::clicked, &panel, [&]() {
            const QString found = AskWhatToDraw();
            if (found.isEmpty()) {
                return;
            }
            if (file->findData(found) < 0) {
                const QSignalBlocker quiet(file);
                file->addItem(QFileInfo(found).completeBaseName(), found);
            }
            file->setCurrentIndex(file->findData(found));
        });
    }
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    connect(side, &QComboBox::currentIndexChanged, &panel, [&](int chosen) {
        if (chosen >= 0 && chosen < static_cast<int>(std::size(kSides))) {
            frame = drawing::FrameOf(kSides[chosen]);
            isPictorial = chosen == kIsometric;
            preview();
        }
    });
    connect(drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview); // The scale follows from the size of the views.
    connect(drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel, preview);
    connect(drawingCanvas_, &DrawingCanvas::BaseTurned, &panel, [&](const drawing::Frame& turned, bool pictorial) {
        frame = turned;
        isPictorial = pictorial;
        ShowSide(*side, frame);
        preview();
    });
    connect(drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel, [&](bool isAccepted) { isAccepted ? panel.accept() : panel.reject(); });
    panel.SetCheck([&]() {
        Drawing next = drawing_.Get();
        const auto built = build(next, false);
        return built ? QString() : QString::fromStdString(built.error);
    });
    const Sheet& sheet = drawingCanvas_->CurrentSheet();
    View first = *baseFor(sheet);
    first.scale = drawing::ScaleWithRoom(first.scale, [&](double smaller) {
        Drawing trial = drawing_.Get();
        first.scale = smaller;
        const int id = drawing::PlaceView(trial, trial.sheets[index], model(), first, drawing::FreeCenter(sheet, model(), first, taken));
        return drawing::HaveRoom(trial.sheets[index], model(), {id}, taken);
    });
    drawingCanvas_->StartPlacing(drawing_.Get().nextId, drawing::FreeCenter(sheet, model(), first, taken));
    preview();
    const bool accepted = panel.Run() && (!sizes->isChecked() || WaitForViews(model(), this)); // Only a finished view can be measured.
    if (accepted) {
        Drawing done = drawing_.Get();
        static_cast<void>(build(done, false));
        drawingCanvas_->StopPlacing();
        drawingCanvas_->Edit(tr("Base View"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
        emit StatusMessage(tr("Drag a view to move it. Double-click it to change it. Projected View adds more views."));
    } else {
        drawingCanvas_->StopPlacing();
    }
}

void DesktopWorkspace::OnEditDrawingItem(int id) {
    ParameterDialog::RunCommand(this, [this, id]() {
        const auto& sheet = drawingCanvas_->CurrentSheet();
        if (id == 0) {
            OnSheetSetup();
        } else if (drawing::FindView(sheet, id)) {
            EditDrawingView(id);
        } else if (drawing::FindDimension(sheet, id)) {
            EditDrawingDimension(id);
        } else if (const auto* note = drawing::FindNote(sheet, id)) {
            EditDrawingNote(*note);
        } else if (const auto* symbol = drawing::FindSymbol(sheet, id)) {
            EditDrawingSymbol(*symbol);
        } else if (const auto* table = drawing::FindTable(sheet, id)) {
            if (table->kind == drawing::TableKind::Revisions) {
                OnRevisionTable();
            } else if (table->kind == drawing::TableKind::Harness) {
                EditHarnessScale(id);
            } else if (table->kind == drawing::TableKind::Custom) {
                EditCustomTable(id);
            } else if (table->kind == drawing::TableKind::Parts) {
                EditPartsList(id);
            } else {
                emit StatusMessage(tr("This table follows the model. Drag it to move it."));
            }
        } else if (drawing::FindMagnet(sheet, id)) {
            EditMagneticLine(id);
        } else if (drawing::FindSketch(sheet, id)) {
            EditDrawingSketch(id);
        } else if (drawing::FindPicture(sheet, id)) {
            EditDrawingPicture(id);
        } else if (drawing::FindCenter(sheet, id)) {
            emit StatusMessage(tr("This line follows the model. Press Delete to remove it."));
        }
    });
}

void DesktopWorkspace::EditDrawingView(int id) {
    const View old = *drawing::FindView(drawingCanvas_->CurrentSheet(), id);
    const auto& model = drawingCanvas_->CurrentModel();
    const bool isDraft = old.kind == ViewKind::Draft;
    const bool hasParent = old.kind != ViewKind::Base && !isDraft;
    const bool isFlat = !old.flat.empty();
    const bool isLettered = old.kind == ViewKind::Section || old.kind == ViewKind::Detail;

    ParameterDialog panel(tr("Edit View"), this);
    QComboBox* side = nullptr;
    QComboBox* parts = nullptr;
    const int source = drawing::SourceOf(drawingCanvas_->CurrentSheet(), old);
    const auto choices = DrawingArrangements(source);
    if (!hasParent && !isFlat && !isDraft) {
        parts = AddArrangement(panel, choices, old.arrangement);
        panel.SetShown(parts, old.arrangement != 0 || (choices.size() > 1 && CountOfBodies(source) > 1));
        side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
        ShowSide(*side, old.frame);
    }
    drawing::Frame frame = old.frame;
    bool isPictorial = old.pictorial;
    const bool mayFollow = hasParent && old.kind != ViewKind::Detail;
    auto* scale = AddScale(panel, mayFollow ? tr("As its parent") : QString());
    if (mayFollow && old.scaleOfParent) {
        scale->setCurrentIndex(0);
    } else {
        scale->setCurrentText(QString::fromStdString(drawing::ScaleText(old.scale)));
    }
    auto* name = panel.AddText(QStringLiteral("name"), isLettered ? tr("Letter:") : tr("Name of the view:"), QString::fromStdString(old.name));
    auto* label = panel.AddCheck(QStringLiteral("label"), isLettered ? tr("Letter on the sheet") : tr("Name on the sheet"), old.showLabel);
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), old.hiddenLines);
    auto* tangent = panel.AddCheck(QStringLiteral("tangentEdges"), tr("Edges between smooth faces"), old.tangentEdges);
    auto* threads = panel.AddCheck(QStringLiteral("threads"), tr("Thread lines"), old.threads);
    auto* marks = panel.AddCheck(QStringLiteral("centerMarks"), tr("Center marks and center lines"), old.centerMarks);
    auto* annotations = panel.AddCheck(QStringLiteral("annotations"), tr("Annotations of the model"), old.annotations);
    auto* shaded = panel.AddCheck(QStringLiteral("shaded"), tr("Shaded"), old.shaded);
    auto* bendNotes = panel.AddCheck(QStringLiteral("bendNotes"), tr("Angle and radius at each bend"), old.bendNotes);
    for (auto* ofFolded : {hidden, tangent, threads, annotations, shaded}) {
        panel.SetShown(ofFolded, !isFlat && !isDraft);
    }
    panel.SetShown(marks, !isDraft);
    panel.SetShown(bendNotes, isFlat);
    panel.SetShown(annotations, !isFlat && !isDraft && drawing::ArrangementOf(drawingCanvas_->CurrentSheet(), old) == 0);
    const bool hasBreaks = std::any_of(old.breaks.begin(), old.breaks.end(), [](const drawing::ViewBreak& part) { return !part.ofParent; });
    auto* breaks = hasBreaks ? panel.AddCheck(QStringLiteral("breaks"), tr("Leave out what is between the break lines"), true) : nullptr;
    auto* crop = old.crop ? panel.AddCheck(QStringLiteral("crop"), tr("Show only what is inside the frame"), true) : nullptr;
    auto* breakOuts = old.breakOuts.empty() ? nullptr : panel.AddCheck(QStringLiteral("breakOuts"), tr("Show the inside at the break-outs"), true);
    auto* slices = old.slices.empty() ? nullptr : panel.AddCheck(QStringLiteral("slices"), tr("Show only the slices"), true);
    auto* overlays = old.overlays.empty() ? nullptr : panel.AddCheck(QStringLiteral("overlays"), tr("Show the other positions of the parts"), true);
    QCheckBox* aligned = nullptr;
    if (mayFollow && !old.pictorial) {
        aligned = panel.AddCheck(QStringLiteral("aligned"), tr("In line with its parent"), !old.isFree);
    }
    QComboBox* method = nullptr;
    auto unfolded = old;
    unfolded.cutUnfolds = true;
    if (drawing::IsUnfolded(unfolded)) {
        method = panel.AddChoice(QStringLiteral("method"), tr("Slanted parts of the line:"), {tr("Aligned, turned flat in true size"), tr("Projected, as seen from the front")});
        method->setCurrentIndex(old.cutUnfolds ? 0 : 1);
    }
    // A section can leave some of the parts whole.
    QListWidget* whole = nullptr;
    const auto known = drawing::InfoOf(drawingCanvas_->Info(), source);
    if ((old.kind == ViewKind::Section || !old.breakOuts.empty()) && CountOfBodies(source) > 1) {
        whole = panel.AddList(QStringLiteral("whole"), tr("Checked parts are not cut:"), false);
        const std::set<std::string> uncut(old.whole.begin(), old.whole.end());
        for (std::size_t i = 0; i < known.parts.size(); ++i) {
            const auto& part = known.parts[i];
            if (part.bodies.empty()) {
                continue;
            }
            auto* row = new QListWidgetItem(QString::fromStdString(part.name), whole);
            row->setData(Qt::UserRole, static_cast<int>(i));
            const auto count = std::count_if(part.bodies.begin(), part.bodies.end(), [&](const std::string& body) { return uncut.contains(body); });
            row->setCheckState(count == static_cast<std::ptrdiff_t>(part.bodies.size()) ? Qt::Checked : count > 0 ? Qt::PartiallyChecked
                                                                                                                  : Qt::Unchecked);
        }
    }
    QComboBox* fence = nullptr;
    if (old.kind == ViewKind::Detail) {
        fence = panel.AddChoice(QStringLiteral("fence"), tr("Shape:"), {tr("Circle"), tr("Rectangle")});
        fence->setCurrentIndex(old.detailHalf ? 1 : 0);
    }
    const auto center = drawing::ToSheet(old, model.Geometry(drawingCanvas_->CurrentSheet(), old)->Center());
    const auto change = [&](Drawing& drawing, Sheet& sheet, bool withNext) {
        drawing::ChangeInPlace(drawing, sheet, Centers(model), [&]() {
            View& view = *drawing::FindView(sheet, id);
            if (side) {
                view.frame = frame;
                view.pictorial = isPictorial;
            }
            if (parts) {
                view.arrangement = choices[static_cast<std::size_t>(parts->currentIndex())].second;
            }
            view.scaleOfParent = mayFollow && scale->currentText() == scale->itemText(0);
            view.scale = ScaleOf(scale).value_or(view.scale);
            view.hiddenLines = hidden->isChecked();
            view.tangentEdges = tangent->isChecked();
            view.threads = threads->isChecked();
            if (method) {
                view.cutUnfolds = method->currentIndex() == 0;
            }
            if (whole) {
                std::set<std::string> uncut(old.whole.begin(), old.whole.end());
                for (int i = 0; i < whole->count(); ++i) {
                    const auto state = whole->item(i)->checkState();
                    for (const auto& body : known.parts[static_cast<std::size_t>(whole->item(i)->data(Qt::UserRole).toInt())].bodies) {
                        if (state == Qt::Checked) {
                            uncut.insert(body);
                        } else if (state == Qt::Unchecked) {
                            uncut.erase(body);
                        }
                    }
                }
                view.whole.assign(uncut.begin(), uncut.end());
            }
            view.centerMarks = marks->isChecked();
            view.annotations = annotations->isChecked();
            view.shaded = shaded->isChecked();
            view.bendNotes = bendNotes->isChecked();
            if (breaks && !breaks->isChecked()) {
                view.breaks.clear();
            }
            if (crop && !crop->isChecked()) {
                view.crop.reset();
            }
            if (breakOuts && !breakOuts->isChecked()) {
                view.breakOuts.clear();
            }
            if (slices && !slices->isChecked()) {
                view.slices.clear();
            }
            if (overlays && !overlays->isChecked()) {
                view.overlays.clear();
            }
            if (aligned) {
                view.isFree = !aligned->isChecked();
            }
            if (fence && (fence->currentIndex() == 1) != view.detailHalf.has_value()) {
                view.detailHalf = fence->currentIndex() == 1 ? std::optional(kernel::Vec2{view.detailRadius, view.detailRadius}) : std::nullopt;
            }
            if (const auto typed = name->text().trimmed().toStdString(); !typed.empty() || !isLettered) {
                view.name = typed;
            }
            view.showLabel = label->isChecked() && (!view.name.empty() || isFlat);
        });
        if (const auto& placing = drawingCanvas_->CurrentPlacing()) {
            drawing::MoveView(sheet, id, {placing->base.u - center.u, placing->base.v - center.v});
            std::vector<int> added;
            PlaceBeside(drawing, sheet, model, id, *placing, withNext, added);
        }
    };
    const auto isScaleGood = [&]() { return ScaleOf(scale) || (mayFollow && scale->currentText() == scale->itemText(0)); };
    const auto preview = [&]() {
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())], true);
        drawingCanvas_->SetPreview(std::move(next));
        panel.SetMessage(isScaleGood() ? QString() : ScaleHelp());
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    if (side) {
        panel.AddNote(QStringLiteral("placingHelp"))->setText(PlacingHelp());
        connect(side, &QComboBox::currentIndexChanged, &panel, [&](int chosen) {
            if (chosen >= 0 && chosen < static_cast<int>(std::size(kSides))) {
                frame = drawing::FrameOf(kSides[chosen]);
                isPictorial = chosen == kIsometric;
                preview();
            }
        });
        connect(drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview);
        connect(drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel, preview);
        connect(drawingCanvas_, &DrawingCanvas::BaseTurned, &panel, [&](const drawing::Frame& turned, bool pictorial) {
            frame = turned;
            isPictorial = pictorial;
            ShowSide(*side, frame);
            preview();
        });
        connect(drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel, [&](bool isAccepted) { isAccepted ? panel.accept() : panel.reject(); });
        drawingCanvas_->StartPlacing(id, center);
    }
    panel.SetCheck([&]() { return isScaleGood() ? QString() : ScaleHelp(); });
    preview(); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    Drawing done = drawing_.Get();
    if (accepted) {
        change(done, done.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())], false);
    }
    drawingCanvas_->StopPlacing();
    if (accepted) {
        drawingCanvas_->Edit(tr("Edit View"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
    }
}

void DesktopWorkspace::EditBreakOut(int viewId, std::size_t index, drawing::BreakOut breakOut) {
    const auto& model = drawingCanvas_->CurrentModel();
    const bool isNew = index >= drawing::FindView(drawingCanvas_->CurrentSheet(), viewId)->breakOuts.size();
    const auto change = [&](Drawing&, Sheet& sheet) {
        auto& view = *drawing::FindView(sheet, viewId);
        auto& all = view.breakOuts;
        if (all.empty() && view.kind != ViewKind::Section) {
            view.whole = model.StayingWhole(drawing::SourceOf(sheet, view)); // Bolts and the like are never cut.
        }
        if (index < all.size()) {
            all[index] = breakOut;
        } else {
            all.push_back(breakOut);
        }
    };
    ParameterDialog panel(isNew ? tr("Break Out") : tr("Edit Break-Out"), this);
    auto* how = panel.AddChoice(QStringLiteral("how"), tr("How deep:"), {tr("To the middle"), tr("Distance")});
    how->setCurrentIndex(breakOut.depth ? 1 : 0);
    auto* depth = panel.AddLength(QStringLiteral("depth"), tr("Depth:"), breakOut.depth.value_or(10.0), 0.01, 1.0e6);
    auto* found = panel.AddNote(QStringLiteral("breakOutDepth"));
    auto* smooth = panel.AddCheck(QStringLiteral("smooth"), tr("Rounded outline"), breakOut.smooth);
    double suggested = breakOut.depth ? -1.0 : depth->value(); // Until the user types a depth
    const auto preview = [&]() {
        breakOut.smooth = smooth->isChecked();
        breakOut.depth = how->currentIndex() == 1 ? std::optional(depth->value()) : std::nullopt;
        panel.SetShown(depth, how->currentIndex() == 1);
        Drawing next = drawing_.Get();
        auto& sheet = next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())];
        if (drawing::IsUsable(breakOut)) {
            change(next, sheet);
        }
        const auto geometry = model.Geometry(sheet, *drawing::FindView(sheet, viewId));
        const QString message = drawing::IsUsable(breakOut) ? QString::fromStdString(geometry->error) : tr("The rounded outline crosses itself.");
        QString explained = tr("Measured from the front of the part.");
        if (message.isEmpty() && !breakOut.depth && index < geometry->breakOutDepths.size()) {
            const double middle = geometry->breakOutDepths[index];
            const double unit = drawingCanvas_->Info().unit;
            explained = tr("The middle of the hole, or of the part, is %1 %2 from the front.").arg(QString::fromStdString(drawing::NumberText(middle / unit, unit > 1.0 ? 3 : 2)), unit > 1.0 ? tr("in") : tr("mm"));
            if (depth->value() == suggested) { // To start from when the user wants to type it
                const QSignalBlocker blocker(depth);
                depth->setValue(middle);
                suggested = depth->value();
            }
        }
        found->setText(explained);
        panel.SetMessage(message);
        drawingCanvas_->SetPreview(std::move(next));
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    connect(drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview);
    panel.SetCheck([&]() { return drawing::IsUsable(breakOut) ? QString() : tr("The rounded outline crosses itself."); });
    preview();
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Break Out"), change);
    }
}

void DesktopWorkspace::EditDrawingDimension(int id) {
    const auto old = *drawing::FindDimension(drawingCanvas_->CurrentSheet(), id);
    const auto geometry = [&]() {
        const auto& sheet = drawingCanvas_->CurrentSheet();
        return drawingCanvas_->CurrentModel().Geometry(sheet, *drawing::FindView(sheet, old.view));
    }();
    ParameterDialog panel(tr("Edit Dimension"), this);
    std::vector<std::pair<int, std::string>> styles;
    for (const auto& style : drawing_.Get().styles.dimensions) {
        styles.emplace_back(style.id, style.name);
    }
    // A size that the part was made with changes the part.
    const std::string sizeId = drawing::ModelSizeOf(old);
    const int source = [&]() {
        const auto& sheet = drawingCanvas_->CurrentSheet();
        return drawing::SourceOf(sheet, *drawing::FindView(sheet, old.view));
    }();
    SizeInPart size;
    ValueBox* inPart = nullptr;
    if (!sizeId.empty()) {
        if (const QString problem = WithDrawnDocument(source, [&]() { size = SizeOfPart(sizeId); }); !problem.isEmpty()) {
            size.problem = problem;
        }
        if (size.problem.isEmpty()) {
            panel.SetEvaluator([this, source](const QString& formula) {
                std::optional<double> value;
                static_cast<void>(WithDrawnDocument(source, [&]() { value = FormulaEvaluator()(formula); }));
                return value;
            });
            const QString label = tr("Size in %1:").arg(size.feature);
            constexpr double kMost = 1.0e5;
            inPart = old.kind == drawing::DimensionKind::Angle ? panel.AddAngle(QStringLiteral("inPart"), label, size.value, 0.01, 179.99)
                                                               : panel.AddLength(QStringLiteral("inPart"), label, size.value, 0.001, kMost);
            if (!size.formula.isEmpty()) {
                inPart->SetFormula(size.formula);
            }
            inPart->setToolTip(tr("Changes the part itself. The drawing follows."));
        } else {
            panel.AddNote(QStringLiteral("inPartNote"))->setText(size.problem);
        }
    }
    // A circle can be measured in several ways, and a distance can go to its center or to one of its sides.
    using Kind = drawing::DimensionKind;
    using End = drawing::AnchorKind;
    static constexpr Kind kRound[] = {Kind::Diameter, Kind::Radius, Kind::ArcLength};
    QComboBox* round = nullptr;
    QCheckBox* jog = nullptr;
    if (drawing::IsRound(old.kind)) {
        round = panel.AddChoice(QStringLiteral("round"), tr("Shows:"), {tr("Diameter"), tr("Radius"), tr("Length of the arc")});
        round->setCurrentIndex(old.kind == Kind::Diameter ? 0 : old.kind == Kind::Radius ? 1 : 2);
        jog = panel.AddCheck(QStringLiteral("jog"), tr("Folded line, for a center that is far away"), old.jog);
    }
    static constexpr End kEnds[] = {End::Center, End::Nearest, End::Farthest};
    std::array<QComboBox*, 2> ends{};
    if (old.kind == Kind::Horizontal || old.kind == Kind::Vertical || old.kind == Kind::Aligned) {
        for (std::size_t i = 0; i < 2 && old.anchors.size() == 2; ++i) {
            const auto now = std::find(std::begin(kEnds), std::end(kEnds), old.anchors[i].kind);
            if (now != std::end(kEnds) && drawing::IsOnCircle(*geometry, old.anchors[i])) {
                ends[i] = panel.AddChoice(QStringLiteral("end%1").arg(i + 1), i == 0 ? tr("From the circle's:") : tr("To the circle's:"),
                                          {tr("Center"), tr("Nearest side"), tr("Farthest side")});
                ends[i]->setCurrentIndex(static_cast<int>(now - std::begin(kEnds)));
            }
        }
    }
    auto* gaps = drawing::IsRound(old.kind) || old.kind == Kind::Angle
                     ? nullptr
                     : panel.AddCheck(QStringLiteral("clear"), tr("Gaps where its lines cross other dimensions"), old.clear);
    auto* prefix = panel.AddText(QStringLiteral("prefix"), tr("Text before:"), QString::fromStdString(old.prefix));
    if (!drawing::IsRound(old.kind) && old.kind != Kind::Angle) {
        auto* diameter = panel.AddButton(QStringLiteral("diameterSign"), tr("\u00d8 before the size"));
        diameter->setToolTip(tr("Says that the size is a diameter. A second click takes the sign away."));
        connect(diameter, &QPushButton::clicked, &panel, [prefix]() {
            const QString sign(QChar(0x00d8));
            const QString text = prefix->text();
            prefix->setText(text.contains(sign) ? QString(text).remove(sign) : text + sign);
        });
    }
    auto* suffix = panel.AddText(QStringLiteral("suffix"), tr("Text after:"), QString::fromStdString(old.suffix));
    for (auto* text : {prefix, suffix}) {
        text->setToolTip(tr("ASME signs: (CB) counterbore, (CS) countersink, (SF) spotface, (DEEP) depth, (SQ) square, (ST) statistical "
                            "tolerance, (CF) continuous feature, (E) and other letters in a circle. Write a count as 4X."));
    }
    auto* style = AddStyleChoice(panel, styles, old.style);
    auto* decimals = panel.AddCount(QStringLiteral("decimals"), tr("Decimals:"), old.decimals, 0, 6);
    connect(style, &QComboBox::currentIndexChanged, &panel, [&]() {
        decimals->setValue(drawing::DimensionStyleOf(drawing_.Get().styles, style->currentData().toInt()).decimals);
    });
    auto* tolerance = panel.AddChoice(QStringLiteral("tolerance"), tr("Tolerance:"),
                                      {tr("None"), tr("Symmetric (±)"), tr("Upper and lower"), tr("Limits")});
    tolerance->setCurrentIndex(static_cast<int>(old.tolerance));
    const bool isAngle = old.kind == drawing::DimensionKind::Angle;
    const auto add = [&](const QString& name, const QString& label, double value) {
        return isAngle ? panel.AddAngle(name, label, value, -1000.0, 1000.0) : panel.AddLength(name, label, value, -1000.0, 1000.0);
    };
    auto* upper = add(QStringLiteral("upper"), tr("Upper:"), old.upper);
    auto* lower = add(QStringLiteral("lower"), tr("Lower:"), old.lower);
    auto* meaning = panel.AddChoice(QStringLiteral("meaning"), tr("Meaning:"),
                                    {tr("Size to keep"), tr("Exact, in a box"), tr("Reference, in brackets")});
    meaning->setCurrentIndex(old.basic ? 1 : old.reference ? 2 : 0);
    const auto change = [&](Drawing&, Sheet& sheet) {
        auto& d = *drawing::FindDimension(sheet, id);
        d.prefix = prefix->text().toStdString();
        if (round) {
            const auto sign = [](Kind kind) { return std::string(kind == Kind::Diameter ? "\u00d8" : kind == Kind::Radius ? "R" : ""); };
            d.kind = kRound[static_cast<std::size_t>(std::max(0, round->currentIndex()))];
            if (d.kind != old.kind && d.prefix == sign(old.kind)) {
                d.prefix = sign(d.kind);
            }
            d.jog = jog->isChecked() && d.kind == Kind::Radius;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            if (ends[i]) {
                d.anchors[i].kind = kEnds[static_cast<std::size_t>(std::max(0, ends[i]->currentIndex()))];
            }
        }
        d.clear = gaps && gaps->isChecked();
        d.suffix = suffix->text().toStdString();
        d.style = style->currentData().toInt();
        d.decimals = decimals->value();
        d.tolerance = static_cast<ToleranceKind>(tolerance->currentIndex());
        d.upper = upper->value();
        d.lower = lower->value();
        d.basic = meaning->currentIndex() == 1;
        d.reference = meaning->currentIndex() == 2;
        if (d.basic || d.reference) {
            d.tolerance = ToleranceKind::None;
        }
    };
    const auto show = [&]() {
        const auto kind = meaning->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance->currentIndex()) : ToleranceKind::None;
        panel.SetShown(tolerance, meaning->currentIndex() == 0);
        if (jog) {
            panel.SetShown(jog, round->currentIndex() == 1);
        }
        panel.SetShown(upper, kind != ToleranceKind::None);
        panel.SetShown(lower, kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits);
    };
    show();
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        show();
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next));
    });
    panel.SetCheck([&]() {
        const auto kind = meaning->currentIndex() == 0 ? static_cast<ToleranceKind>(tolerance->currentIndex()) : ToleranceKind::None;
        const bool hasBoth = kind == ToleranceKind::Deviation || kind == ToleranceKind::Limits;
        return hasBoth && lower->value() > upper->value()                 ? tr("The upper value must not be below the lower one.")
               : kind == ToleranceKind::Symmetric && upper->value() < 0.0 ? tr("The tolerance must not be negative.")
                                                                          : QString();
    });
    drawingCanvas_->SetPreview(drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Edit Dimension"), change);
        if (inPart && (inPart->Formula() != size.formula || (size.formula.isEmpty() && std::abs(inPart->value() - size.value) > 1.0e-9))) {
            static_cast<void>(ChangeSizeOfPart(source, sizeId, inPart->value(), inPart->Formula()));
        }
    }
}

void DesktopWorkspace::EditDrawingNote(drawing::Note note) {
    const bool isMeasured = note.kind != drawing::NoteKind::Text;
    ParameterDialog panel(note.id == 0 ? tr("Text") : isMeasured ? tr("Edit Note") : tr("Edit Text"), this);
    auto* text = panel.AddLines(QStringLiteral("text"), tr("Text:"), QString::fromStdString(note.text));
    if (isMeasured) {
        panel.AddNote(QStringLiteral("measuredHelp"))->setText(tr("%1 stands for the size, which follows the model. Write around it.").arg(QString::fromLatin1(drawing::kMeasuredText)));
    }
    std::vector<std::pair<int, std::string>> styles;
    for (const auto& each : drawing_.Get().styles.texts) {
        styles.emplace_back(each.id, each.name);
    }
    auto* style = AddStyleChoice(panel, styles, note.style);
    const auto heightOfStyle = [&]() { return drawing::TextStyleOf(drawing_.Get().styles, style->currentData().toInt()).height; };
    auto* height = panel.AddLength(QStringLiteral("height"), tr("Letter height:"), note.height > 0.0 ? note.height : heightOfStyle(), 1.0, 50.0);
    connect(style, &QComboBox::currentIndexChanged, &panel, [&]() { height->setValue(heightOfStyle()); });
    text->setFocus();
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        note.text = text->toPlainText().trimmed().toStdString();
        note.style = style->currentData().toInt();
        note.height = std::abs(height->value() - heightOfStyle()) < 1.0e-4 ? 0.0 : height->value(); // 0 follows the style from now on.
        if (note.id == 0) {
            drawingCanvas_->Stick(sheet, drawing::AddNote(drawing, sheet, note));
        } else {
            *drawing::FindNote(sheet, note.id) = note;
        }
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next));
    });
    panel.SetCheck([&]() { return text->toPlainText().trimmed().isEmpty() ? tr("Write the text first.") : QString(); });
    drawingCanvas_->SetPreview(drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Text"), change);
    }
}

void DesktopWorkspace::EditDrawingSymbol(drawing::Symbol symbol) {
    if (std::holds_alternative<drawing::Balloon>(symbol.sign)) {
        EditBalloon(symbol);
        return;
    }
    if (std::holds_alternative<drawing::OwnSign>(symbol.sign)) {
        EditOwnSign(symbol);
        return;
    }
    const QString title = SignTitle(symbol.sign);
    ParameterDialog panel(title, this);
    const auto form = AddSignFields(panel, symbol.sign, drawing_.Get().standard);
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        symbol.sign = form.read();
        if (symbol.id == 0) {
            drawingCanvas_->Stick(sheet, drawing::AddSymbol(drawing, sheet, symbol));
        } else {
            *drawing::FindSymbol(sheet, symbol.id) = symbol;
        }
    };
    const auto preview = [&]() {
        form.show();
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next)); // Nothing else changes the sheet while the panel is open.
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    panel.SetCheck(form.check);
    preview();
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(title, change);
    }
}

// --- Tables ---

void DesktopWorkspace::OnPartsList() {
    if (drawingFile_ ? RequireBodiesToDraw() : RequireBodies()) {
        AddModelTable(drawing::TableKind::Parts, tr("Parts List"));
    }
}

void DesktopWorkspace::OnWeldTable() {
    GoToSheet();
    const auto annotations = drawingCanvas_->CurrentModel().Annotations(DrawnIdInUse());
    if (std::none_of(annotations.begin(), annotations.end(), [](const auto& each) { return each.weld && each.weld->length > 0.0; })) {
        Refuse(tr("The model has no welds. Add them with Annotate > Weld Symbol, and pick both faces of the joint."));
        return;
    }
    AddModelTable(drawing::TableKind::Welds, tr("Weld Table"));
}

void DesktopWorkspace::OnHarnessSheet() {
    const auto info = DrawingInfo();
    if (info.harnesses.empty()) {
        Refuse(tr("The model has no cable. Make one with Design > Harness first."));
        return;
    }
    GoToSheet();
    ParameterDialog panel(tr("Harness Drawing"), this);
    QStringList names;
    for (const auto& harness : info.harnesses) {
        names << QString::fromStdString(harness.name);
    }
    auto* cable = panel.AddChoice(QStringLiteral("harness"), tr("Cable:"), names);
    auto* board = panel.AddCheck(QStringLiteral("board"), tr("Cable laid flat"), true);
    auto* wires = panel.AddCheck(QStringLiteral("wires"), tr("Wire list"), true);
    auto* pins = panel.AddCheck(QStringLiteral("pins"), tr("Connector table"), true);
    auto* scale = AddScale(panel, tr("Automatic"));
    const auto chosen = [&]() -> const drawing::HarnessSheet& { return info.harnesses[static_cast<std::size_t>(std::max(0, cable->currentIndex()))]; };
    std::vector<int> added;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        std::vector<drawing::TableKind> kinds;
        if (board->isChecked()) {
            kinds.push_back(drawing::TableKind::Harness);
        }
        if (wires->isChecked()) {
            kinds.push_back(drawing::TableKind::HarnessWires);
        }
        if (pins->isChecked()) {
            kinds.push_back(drawing::TableKind::HarnessPins);
        }
        added = drawing::PlaceHarness(drawing, sheet, info, chosen().id, kinds, ScaleOf(scale).value_or(0.0));
    };
    const auto update = [&]() {
        panel.SetShown(cable, names.size() > 1);
        panel.SetShown(scale, board->isChecked());
        panel.SetMessage(board->isChecked() && !chosen().problem.empty() ? QString::fromStdString(chosen().problem) + QLatin1Char('.') : QString());
        Drawing preview = drawing_.Get();
        change(preview, preview.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(preview));
    };
    panel.SetCheck([&]() {
        if (!board->isChecked() && !wires->isChecked() && !pins->isChecked()) {
            return tr("Choose at least one part of the drawing.");
        }
        return board->isChecked() && !ScaleOf(scale) && scale->currentText() != scale->itemText(0) ? ScaleHelp() : QString();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, update);
    update();
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Harness Drawing"), change);
        if (!added.empty()) {
            drawingCanvas_->SelectItem(added.front());
        }
        emit StatusMessage(tr("The drawing follows the cable. Drag its parts to move them."));
    }
}

void DesktopWorkspace::EditHarnessScale(int id) {
    ParameterDialog panel(tr("Harness Drawing"), this);
    auto* scale = AddScale(panel, QString());
    scale->setCurrentText(QString::fromStdString(drawing::ScaleText(drawing::FindTable(drawingCanvas_->CurrentSheet(), id)->scale)));
    panel.SetCheck([&]() { return ScaleOf(scale) ? QString() : ScaleHelp(); });
    if (panel.Run()) {
        drawingCanvas_->Edit(tr("Harness Drawing"), [&](Drawing&, Sheet& sheet) {
            if (auto* table = drawing::FindTable(sheet, id)) {
                table->scale = ScaleOf(scale).value_or(table->scale);
            }
        });
    }
}

void DesktopWorkspace::AddModelTable(drawing::TableKind kind, const QString& title) {
    GoToSheet();
    const auto& shown = drawingCanvas_->CurrentSheet();
    const auto& tables = shown.tables;
    // In a drawing of several files, a table belongs to the file that this view shows.
    const int source = DrawnIdInUse();
    int view = 0;
    if (drawingFile_) {
        for (const auto& each : shown.views) {
            view = view == 0 && drawing::SourceOf(shown, each) == source ? each.id : view;
        }
    }
    const auto old = std::find_if(tables.begin(), tables.end(), [&](const drawing::Table& table) {
        const auto* of = drawing::FindView(shown, table.view);
        return table.kind == kind && (!drawingFile_ || (of && drawing::SourceOf(shown, *of) == source));
    });
    if (old != tables.end()) {
        drawingCanvas_->SelectItem(old->id);
        emit StatusMessage(tr("This sheet already has this table."));
        return;
    }
    int added = 0;
    drawingCanvas_->Edit(title, [&](Drawing& drawing, Sheet& sheet) {
        added = drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), view, {}, {}});
        drawing::MoveToFreePlace(drawing, static_cast<std::size_t>(drawingCanvas_->SheetIndex()), added, drawingCanvas_->CurrentModel(), DrawingInfo());
    });
    drawingCanvas_->SelectItem(added);
    emit StatusMessage(tr("The list follows the model. Drag it to move it."));
}

void DesktopWorkspace::OnRevisionTable() {
    GoToSheet();
    const auto kind = drawing::TableKind::Revisions;
    const auto& tables = drawingCanvas_->CurrentSheet().tables;
    const auto old = std::find_if(tables.begin(), tables.end(), [&](const drawing::Table& table) { return table.kind == kind; });
    const int id = old == tables.end() ? 0 : old->id;
    const auto lines = old == tables.end() ? std::vector<drawing::Revision>{} : old->revisions;
    // A comes first, and after B comes C. After 4 comes 5.
    const std::string last = lines.empty() ? drawing::LastRevision(drawing_.Get()) : lines.back().name;
    bool isNumber = false;
    const int number = QString::fromStdString(last).toInt(&isNumber);
    const std::string next = isNumber                                              ? std::to_string(number + 1)
                             : last.size() == 1 && last[0] >= 'A' && last[0] < 'Z' ? std::string(1, static_cast<char>(last[0] + 1))
                             : last.empty()                                        ? std::string("A")
                                                                                   : std::string();
    const drawing::Revision fresh{next, {}, DrawingInfo().date};

    ParameterDialog panel(tr("Revision Table"), this);
    QStringList names{tr("New revision")};
    for (const auto& line : lines) {
        names << QString::fromStdString(line.name + "  " + line.description);
    }
    auto* which = panel.AddChoice(QStringLiteral("entry"), tr("Line:"), names);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Revision:"), QString::fromStdString(fresh.name));
    auto* description = panel.AddText(QStringLiteral("description"), tr("Description:"), QString());
    auto* date = panel.AddText(QStringLiteral("date"), tr("Date:"), QString::fromStdString(fresh.date));
    auto* remove = panel.AddCheck(QStringLiteral("remove"), tr("Remove this line"), false);
    panel.SetShown(remove, false);
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        const int table = id != 0 ? id : drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), 0, {}, {}});
        auto& revisions = drawing::FindTable(sheet, table)->revisions;
        const drawing::Revision line{name->text().trimmed().toStdString(), description->text().trimmed().toStdString(), date->text().trimmed().toStdString()};
        const int index = which->currentIndex() - 1;
        if (index < 0) {
            revisions.push_back(line);
        } else if (remove->isChecked()) {
            revisions.erase(revisions.begin() + index);
        } else {
            revisions[static_cast<std::size_t>(index)] = line;
        }
    };
    const auto preview = [&]() {
        Drawing shown = drawing_.Get();
        change(shown, shown.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(shown));
    };
    connect(which, &QComboBox::currentIndexChanged, &panel, [&](int index) {
        const auto& line = index > 0 ? lines[static_cast<std::size_t>(index - 1)] : fresh;
        {
            const QSignalBlocker quietName(name);
            const QSignalBlocker quietDescription(description);
            const QSignalBlocker quietDate(date);
            const QSignalBlocker quietRemove(remove);
            name->setText(QString::fromStdString(line.name));
            description->setText(QString::fromStdString(line.description));
            date->setText(QString::fromStdString(line.date));
            remove->setChecked(false);
        }
        panel.SetShown(remove, index > 0);
        preview();
    });
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    panel.SetCheck([&]() { return name->text().trimmed().isEmpty() ? tr("Write the revision first.") : QString(); });
    preview(); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Revision Table"), change);
    }
}

// --- Sheets ---

void DesktopWorkspace::OnNewSheet() {
    GoToSheet();
    drawingCanvas_->Edit(tr("New Sheet"), [](Drawing& drawing, Sheet&) { drawing::AddSheet(drawing); });
    sheetTabs_->setCurrentIndex(sheetTabs_->count() - 1);
    drawingCanvas_->FitAll();
}

void DesktopWorkspace::OnDeleteSheet() {
    if (drawing_.Get().sheets.size() < 2) {
        return;
    }
    const auto index = drawingCanvas_->SheetIndex();
    drawingCanvas_->Edit(tr("Delete Sheet"), [index](Drawing& drawing, Sheet&) { drawing.sheets.erase(drawing.sheets.begin() + index); });
}

void DesktopWorkspace::OnSheetSetup() { EditSheet(true); }

void DesktopWorkspace::OnEditSheet() { EditSheet(false); }

/// The panel of the sheet that is shown, with or without what all sheets share.
void DesktopWorkspace::EditSheet(bool withDrawing) {
    GoToSheet();
    const Drawing old = drawing_.Get();
    const Sheet& sheet = drawingCanvas_->CurrentSheet();
    const auto info = DrawingInfo();
    const auto& model = drawingCanvas_->CurrentModel();

    const QString command = withDrawing ? tr("Sheet Setup") : tr("Edit Sheet");
    ParameterDialog panel(command, this);
    auto* name = panel.AddText(QStringLiteral("sheetName"), tr("Sheet name:"), QString::fromStdString(sheet.name));
    QStringList sizes;
    std::vector<drawing::SheetSize> papers;
    int current = -1;
    for (const auto& size : drawing::kSheetSizes) {
        const auto isPaper = [&](double width, double height) { return std::abs(size.width - width) < 0.01 && std::abs(size.height - height) < 0.01; };
        if (size.width < size.height) {
            continue; // Portrait is a choice of its own.
        }
        if (isPaper(sheet.width, sheet.height) || isPaper(sheet.height, sheet.width)) {
            current = static_cast<int>(papers.size());
        }
        papers.push_back(size);
        sizes << QString::fromLatin1(size.name);
    }
    auto* size = panel.AddChoice(QStringLiteral("sheetSize"), tr("Paper:"), sizes);
    size->setCurrentIndex(current);
    auto* way = panel.AddChoice(QStringLiteral("paperOrientation"), tr("Orientation:"), {tr("Landscape"), tr("Portrait")});
    way->setCurrentIndex(sheet.height > sheet.width ? 1 : 0);
    auto* corner = panel.AddChoice(QStringLiteral("blockCorner"), tr("Title block:"), {tr("Lower right"), tr("Lower left"), tr("Upper right"), tr("Upper left")});
    corner->setCurrentIndex(static_cast<int>(sheet.corner));
    auto* ownRevision = panel.AddText(QStringLiteral("sheetRevision"), tr("Sheet revision:"), QString::fromStdString(sheet.revision));
    ownRevision->setToolTip(tr("Only for this sheet. An empty field takes the revision of the drawing."));
    ownRevision->setPlaceholderText(QString::fromStdString(old.titleBlock.revision.empty() ? drawing::LastRevision(old) : old.titleBlock.revision));
    auto* uncounted = panel.AddCheck(QStringLiteral("uncounted"), tr("Leave out of the count"), !sheet.isCounted);
    auto* unprinted = panel.AddCheck(QStringLiteral("unprinted"), tr("Leave out of prints and PDF files"), !sheet.isPrinted);
    auto* projection = panel.AddChoice(QStringLiteral("projection"), tr("Projection:"),
                                       {tr("Third angle (ASME)"), tr("First angle (ISO)")});
    projection->setCurrentIndex(static_cast<int>(old.projection));
    auto* standard = panel.AddChoice(QStringLiteral("standard"), tr("Dimensions:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard->setCurrentIndex(static_cast<int>(old.standard));
    auto* zones = panel.AddCheck(QStringLiteral("zones"), tr("Zones along the border"), old.zones);
    const auto field = [&](const char* id, const QString& label, const std::string& value, const std::string& usual = {}) {
        auto* line = panel.AddText(QString::fromLatin1(id), label, QString::fromStdString(value));
        line->setPlaceholderText(QString::fromStdString(usual));
        return line;
    };
    const auto property = [&](const std::string& key, const std::string& otherwise = {}) {
        const auto it = info.properties.find(key);
        return it == info.properties.end() ? otherwise : it->second;
    };
    auto* title = field("title", tr("Title:"), old.titleBlock.title, property("TITLE", info.title));
    auto* number = field("number", tr("Drawing no.:"), old.titleBlock.number, property("PART NUMBER", info.title));
    auto* author = field("author", tr("Drawn by:"), old.titleBlock.author, property("DESIGNER"));
    auto* revision = field("revision", tr("Revision:"), old.titleBlock.revision, property("REVISION"));
    auto* date = field("date", tr("Date:"), old.titleBlock.date, info.date);
    auto* tolerances = field("tolerances", tr("Tolerances:"), old.titleBlock.tolerances,
                             info.tolerances.empty() ? std::string("X.X \u00b1...; X.XX \u00b1...; ANGLES \u00b1...") : info.tolerances);
    tolerances->setToolTip(tr("What a size without a tolerance of its own may be off. Separate several with a semicolon. "
                              "An empty field takes the general tolerance of the model."));
    std::vector<std::pair<std::string, QLineEdit*>> others;
    if (sheet.block) {
        for (const auto& own : drawing::ExtraFields(*sheet.block)) {
            const auto typed = old.titleBlock.more.find(own);
            const QString label = QString::fromStdString(own);
            others.emplace_back(own, panel.AddText(QStringLiteral("own") + label, tr("%1:").arg(label.left(1) + label.mid(1).toLower()),
                                                   typed == old.titleBlock.more.end() ? QString() : QString::fromStdString(typed->second)));
            others.back().second->setPlaceholderText(QString::fromStdString(property(own)));
        }
    }

    if (!withDrawing) {
        for (QWidget* shared : std::initializer_list<QWidget*>{projection, standard, zones, title, number, author, revision, date, tolerances}) {
            panel.SetShown(shared, false);
        }
        for (const auto& [own, line] : others) {
            panel.SetShown(line, false);
        }
    }

    const auto change = [&](Drawing& drawing, Sheet& shown) {
        if (!name->text().trimmed().isEmpty()) {
            shown.name = name->text().trimmed().toStdString();
        }
        drawing::SetCorner(shown, static_cast<drawing::BlockCorner>(corner->currentIndex()));
        shown.revision = ownRevision->text().trimmed().toStdString();
        shown.isCounted = !uncounted->isChecked();
        shown.isPrinted = !unprinted->isChecked();
        drawing::SetProjection(drawing, static_cast<drawing::Projection>(projection->currentIndex()), Centers(model));
        drawing.standard = static_cast<drawing::DimensionStandard>(standard->currentIndex());
        drawing.zones = zones->isChecked();
        if (size->currentIndex() >= 0) {
            const auto& paper = papers[static_cast<std::size_t>(size->currentIndex())];
            const bool isUpright = way->currentIndex() == 1;
            drawing::ResizeSheet(shown, isUpright ? paper.height : paper.width, isUpright ? paper.width : paper.height);
        }
        drawing.titleBlock = {title->text().trimmed().toStdString(), number->text().trimmed().toStdString(),
                              author->text().trimmed().toStdString(), revision->text().trimmed().toStdString(),
                              date->text().trimmed().toStdString(), tolerances->text().trimmed().toStdString(), drawing.titleBlock.more};
        for (const auto& [own, line] : others) {
            drawing.titleBlock.more[own] = line->text().trimmed().toStdString();
        }
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next));
    });
    drawingCanvas_->SetPreview(drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(command, change);
    }
}

// --- Export ---

void DesktopWorkspace::OnExportDrawing(DrawingFormat format) {
    if (!RequireBodiesToDraw()) {
        return;
    }
    const bool onlyOne = format != DrawingFormat::Pdf; // The other files hold one sheet.
    const auto& all = drawing_.Get().sheets;
    if (!onlyOne && std::none_of(all.begin(), all.end(), [](const Sheet& sheet) { return sheet.isPrinted; })) {
        Refuse(tr("All sheets are left out of PDF files. Right-click a sheet and choose Edit Sheet to change that."));
        return;
    }
    const bool dwg = format == DrawingFormat::Dwg;
    auto program = dwgProgram_;
    if (dwg && program.empty()) {
#ifdef Q_OS_WIN
        constexpr const char* kProgram = "/spark3d-dwg.exe";
#else
        constexpr const char* kProgram = "/spark3d-dwg";
#endif
        program = ToPath(QCoreApplication::applicationDirPath() + QString::fromLatin1(kProgram));
    }
    if (std::error_code ec; dwg && !std::filesystem::is_regular_file(program, ec)) {
        Refuse(tr("DWG files cannot be written on this device. Export the sheet as DXF instead."));
        return;
    }
    const QString kind = dwg ? QStringLiteral(".dwg") : onlyOne ? QStringLiteral(".dxf")
                                                                : QStringLiteral(".pdf");
    QString file = files::SaveFileName(this, dwg ? tr("Export Sheet as DWG") : onlyOne ? tr("Export Sheet as DXF")
                                                                                       : tr("Export Drawing as PDF"),
                                       documentName_ + kind,
                                       dwg ? tr("DWG Files (*.dwg)") : onlyOne ? tr("DXF Files (*.dxf)")
                                                                               : tr("PDF Files (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    const auto model = DrawingModel();
    const auto& kept = drawing_.Get().sheets;
    const bool isEmpty = std::all_of(kept.begin(), kept.end(), [](const Sheet& sheet) { return sheet.views.empty(); });
    std::vector<drawing::SheetGraphics> sheets;
    std::size_t lost = 0;
    std::string error;
    // The file needs finished views. The first round finds out which ones, so the next one has them.
    for (bool isFinished = false; !isFinished;) {
        model->Continue();
        Drawing shown = drawing_.Get();
        sheets.clear();
        lost = 0;
        error.clear();
        if (isEmpty) { // Nobody has made a drawing yet, so make a simple one.
            Sheet& sheet = shown.sheets.front();
            sheet.isPrinted = true;
            if (const auto made = drawing::AddStandardViews(shown, sheet, *model); !made) {
                Refuse(QString::fromStdString(made.error));
                return;
            }
            for (auto& dimension : drawing::OverallDimensions(sheet.views.front(), *model->Geometry(sheet, sheet.views.front()))) {
                drawing::AddDimension(shown, sheet, std::move(dimension));
            }
        }
        const std::size_t first = onlyOne && !isEmpty && drawingCanvas_ ? static_cast<std::size_t>(std::clamp(
                                                                              drawingCanvas_->SheetIndex(), 0, static_cast<int>(shown.sheets.size()) - 1))
                                                                        : 0;
        const std::size_t last = onlyOne ? first + 1 : shown.sheets.size();
        isFinished = true;
        for (std::size_t i = first; i < last; ++i) {
            if (!onlyOne && !shown.sheets[i].isPrinted) {
                continue;
            }
            sheets.push_back(drawing::Compose(shown, i, *model, DrawingInfo()));
            isFinished = isFinished && !sheets.back().pending;
            lost += sheets.back().lost.size();
            if (error.empty() && !sheets.back().errors.empty()) {
                error = sheets.back().errors.front();
            }
        }
        if (!isFinished && !WaitForViews(*model, this)) {
            Refuse(tr("Cancelled. No file was written."));
            return;
        }
    }
    const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
        return dwg       ? drawing::ExportDwg(sheets.front(), path, program)
               : onlyOne ? drawing::ExportDxf(sheets.front(), path)
                         : WriteSheetsPdf(sheets, QString::fromStdU16String(path.u16string()), documentName_);
    });
    const bool leavesPicturesOut = onlyOne && !sheets.front().pictures.empty();
    ReportFile(written, isEmpty ? tr("Exported a drawing with the standard views: %1").arg(file) : tr("Exported drawing: %1").arg(file));
    if (written && lost > 0) {
        Refuse(tr("The file is written, but %1 dimensions have lost their edges and show a question mark.").arg(lost));
    } else if (written && !error.empty()) {
        Refuse(tr("The file is written, but a view is missing. %1").arg(QString::fromStdString(error)));
    } else if (written && leavesPicturesOut) {
        emit StatusMessage(tr("Exported without the pictures and shaded faces, which a %1 file cannot hold: %2").arg(dwg ? QStringLiteral("DWG") : QStringLiteral("DXF"), file));
    }
}

} // namespace spark3d::ui::desktop
