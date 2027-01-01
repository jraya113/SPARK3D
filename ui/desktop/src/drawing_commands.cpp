#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "sheet_painter.hpp"
#include "view_cube_controller.hpp"
#include "workspace_commands.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QMenu>
#include <QProgressDialog>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using sheets::kExplodedParts;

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
                [this](int) { ParameterDialog::RunCommand(this, [this]() { commands_->sheets.OnEditSheet(); }); });
        connect(sheetTabs_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
            if (const int index = sheetTabs_->tabAt(at); index >= 0) {
                sheetTabs_->setCurrentIndex(index);
                QMenu menu;
                menu.addAction(tr("Edit Sheet..."), this, [this]() { ParameterDialog::RunCommand(this, [this]() { commands_->sheets.OnEditSheet(); }); });
                menu.addAction(tr("Delete Sheet"), this, [this]() { ParameterDialog::RunCommand(this, [this]() { commands_->sheets.OnDeleteSheet(); }); })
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
        connect(drawingCanvas_, &DrawingCanvas::EditRequested, &commands_->items, &DrawingItemCommands::OnEditDrawingItem);
        connect(drawingCanvas_, &DrawingCanvas::NotePlaced, this, [this](const drawing::Note& note) {
            ParameterDialog::RunCommand(this, [this, note, isAgain = std::make_shared<bool>(false)]() {
                if (std::exchange(*isAgain, true)) { // The next text gets a place of its own.
                    drawingCanvas_->SetTool(note.view != 0 ? DrawingCanvas::Tool::Leader : DrawingCanvas::Tool::Text);
                } else {
                    commands_->items.EditDrawingNote(note);
                }
            });
        });
        connect(drawingCanvas_, &DrawingCanvas::SymbolPlaced, this, [this](const drawing::Symbol& symbol) {
            ParameterDialog::RunCommand(this, [this, symbol]() { commands_->items.EditDrawingSymbol(symbol); });
        });
        connect(drawingCanvas_, &DrawingCanvas::SymbolFramed, this, [this](const kernel::Vec2& corner, const kernel::Vec2& other) {
            ParameterDialog::RunCommand(this, [this, corner, other]() { commands_->symbols.MakeOwnSymbol(drawing::ShapeFrom(drawingCanvas_->CurrentSheet(), corner, other, drawing_.Get().styles)); });
        });
        connect(drawingCanvas_, &DrawingCanvas::BreakOutDrawn, this, [this](int view, const drawing::BreakOut& breakOut) {
            ParameterDialog::RunCommand(this, [this, view, breakOut]() {
                if (const auto* opened = drawing::FindView(drawingCanvas_->CurrentSheet(), view)) {
                    commands_->views.EditBreakOut(view, opened->breakOuts.size(), breakOut);
                }
            });
        });
        connect(drawingCanvas_, &DrawingCanvas::MenuRequested, &commands_->views, &DrawingViewCommands::ShowDrawingMenu);
        connect(drawingCanvas_, &DrawingCanvas::ToolMenuRequested, &commands_->views, &DrawingViewCommands::ShowDrawingToolMenu);
        connect(drawingCanvas_, &DrawingCanvas::OverlayWanted, this, [this](int view) {
            ParameterDialog::RunCommand(this, [this, view]() { commands_->views.OnOverlayView(view); });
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
    viewCube_->ShowViewCube();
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
    sheets::Arranged arranged{{exploded_.spacing, exploded_.moved}, {}, {}};
    if (partColors_) {
        for (const auto& look : PartColors()) {
            if (look.color) {
                arranged.colors[look.bodyId] = *look.color;
            }
        }
    }
    if (presentation_) {
        arranged.views = PresentedViews();
    }
    auto model = sheets::MakeModel(session_, arranged, source, commands_->annotations.ShownAnnotations());
    model->WorkInBackground(); // Large models take a while, and the window must not freeze meanwhile.
    return model;
}

std::size_t DesktopWorkspace::CountOfBodies(int source) const {
    if (!drawingFile_) {
        return session_.ListBodies().size();
    }
    const auto drawn = drawingFile_->models.find(source);
    return drawn == drawingFile_->models.end() ? 0 : drawn->second.bodies.size();
}

std::vector<DesktopWorkspace::DrawnBody> DesktopWorkspace::DrawnBodies(int source) const {
    if (!drawingFile_) {
        return BodiesToDraw(source);
    }
    const auto drawn = drawingFile_->models.find(source);
    return drawn == drawingFile_->models.end() ? std::vector<DrawnBody>{} : drawn->second.bodies;
}

std::vector<DesktopWorkspace::DrawnBody> DesktopWorkspace::BodiesToDraw(int source) const {
    const auto features = session_.ListFeatures();
    const auto notes = document::ReadBrowserNotes(session_);
    std::vector<DrawnBody> bodies;
    for (const auto& body : session_.ListBodies()) {
        auto& drawn = bodies.emplace_back(DrawnBody{drawing::SourcePrefix(source) + body.id, NameOfPart(body.id)});
        if (notes.bodyNames.contains(body.id) || document::ComponentOfBody(features, body.id).component) {
            continue;
        }
        const auto maker = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.outputBodyId == body.id; });
        if (maker != features.end() && !maker->name.empty()) {
            drawn.step = QString::fromStdString(maker->name);
        }
    }
    return bodies;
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
    return sheets::InfoOf(session_, documentName_.toStdString(), activeMaterial_.name, activeMaterial_.density, PartLines(),
                          [this](const std::string& name, const document::ComponentPart*) { return MaterialNamed(name).density; });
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

// --- Export ---

std::filesystem::path DesktopWorkspace::DwgProgram() const {
#ifdef Q_OS_WIN
    constexpr const char* kProgram = "/spark3d-dwg.exe";
#else
    constexpr const char* kProgram = "/spark3d-dwg";
#endif
    const auto program = dwgProgram_.empty() ? ToPath(QCoreApplication::applicationDirPath() + QString::fromLatin1(kProgram)) : dwgProgram_;
    std::error_code ec;
    return std::filesystem::is_regular_file(program, ec) ? program : std::filesystem::path();
}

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
    const auto program = dwg ? DwgProgram() : std::filesystem::path();
    if (dwg && program.empty()) {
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
    ReportFile(written, isEmpty ? tr("Exported a drawing with the standard views: %1").arg(ShownFile(file)) : tr("Exported drawing: %1").arg(ShownFile(file)));
    if (written && lost > 0) {
        Refuse(tr("The file is written, but %1 dimensions have lost their edges and show a question mark.").arg(lost));
    } else if (written && !error.empty()) {
        Refuse(tr("The file is written, but a view is missing. %1").arg(QString::fromStdString(error)));
    } else if (written && leavesPicturesOut) {
        emit StatusMessage(tr("Exported without the pictures and shaded faces, which a %1 file cannot hold: %2").arg(dwg ? QStringLiteral("DWG") : QStringLiteral("DXF"), ShownFile(file)));
    }
}

bool DesktopWorkspace::RunDrawingPanel(ParameterDialog& panel, const QString& step, const std::function<void(Drawing&, Sheet&)>& change,
                                       const std::function<void()>& show) {
    const auto preview = [&]() {
        if (show) {
            show();
        }
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next)); // Nothing else changes the sheet while the panel is open.
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    preview();
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(step, change);
    }
    return accepted;
}

std::vector<int> DesktopWorkspace::ViewsToChange(bool pictorial) const {
    const auto& sheet = drawingCanvas_->CurrentSheet();
    if (const auto* view = drawing::FindView(sheet, drawingCanvas_->Selected()); view && view->kind != drawing::ViewKind::Draft && (pictorial || !view->pictorial)) {
        return {view->id};
    }
    std::vector<int> all;
    for (const auto& view : sheet.views) {
        if (view.kind != drawing::ViewKind::Draft && (pictorial || !view.pictorial)) {
            all.push_back(view.id);
        }
    }
    return all;
}

} // namespace spark3d::ui::desktop
