#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "part_number.hpp"
#include "sheet_painter.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QFileDialog>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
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

QStringList SideNames() {
    return {DesktopWorkspace::tr("Front"), DesktopWorkspace::tr("Back"), DesktopWorkspace::tr("Left"), DesktopWorkspace::tr("Right"),
            DesktopWorkspace::tr("Top"), DesktopWorkspace::tr("Bottom"), DesktopWorkspace::tr("Isometric")};
}

/// A list of the usual scales in which another one can be typed. `first` comes before them.
QComboBox* AddScale(ParameterDialog& panel, const QString& first) {
    QStringList names;
    if (!first.isEmpty()) {
        names << first;
    }
    for (const double scale : drawing::kScales) {
        names << QString::fromStdString(drawing::ScaleText(scale));
    }
    auto* choice = panel.AddChoice(QStringLiteral("scale"), DesktopWorkspace::tr("Scale:"), names);
    choice->setEditable(true);
    choice->setInsertPolicy(QComboBox::NoInsert);
    QObject::connect(choice, &QComboBox::editTextChanged, &panel, &ParameterDialog::ValueChanged);
    return choice;
}

std::optional<double> ScaleOf(const QComboBox* choice) {
    return drawing::ParseScale(choice->currentText().trimmed().toStdString());
}

QString ScaleHelp() {
    return DesktopWorkspace::tr("Write the scale as 1:2 or 5:1.");
}

/// The middle of a view, for ChangeInPlace.
drawing::CenterOf Centers(const drawing::Model& model) {
    return [&model](const Sheet& sheet, const View& view) { return model.Geometry(sheet, view)->Center(); };
}

} // namespace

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
        });
        connect(sheetTabs_, &QTabBar::tabBarDoubleClicked, this,
                [this](int) { ParameterDialog::RunCommand(this, [this]() { OnSheetSetup(); }); });
        connect(sheetTabs_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
            if (const int index = sheetTabs_->tabAt(at); index >= 0) {
                sheetTabs_->setCurrentIndex(index);
                QMenu menu;
                menu.addAction(tr("Sheet Setup..."), this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnSheetSetup(); }); });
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
        connect(drawingCanvas_, &DrawingCanvas::ToolChanged, this, &DesktopWorkspace::UpdateDrawingButtons);
        connect(drawingCanvas_, &DrawingCanvas::Message, this, &DesktopWorkspace::StatusMessage);
        connect(drawingCanvas_, &DrawingCanvas::EditRequested, this, &DesktopWorkspace::OnEditDrawingItem);
        connect(drawingCanvas_, &DrawingCanvas::NotePlaced, this, [this](const drawing::Note& note) {
            ParameterDialog::RunCommand(this, [this, note]() { EditDrawingNote(note); });
        });
        connect(drawingCanvas_, &DrawingCanvas::SymbolPlaced, this, [this](const drawing::Symbol& symbol) {
            ParameterDialog::RunCommand(this, [this, symbol]() { EditDrawingSymbol(symbol); });
        });
        connect(drawingCanvas_, &DrawingCanvas::MenuRequested, this, &DesktopWorkspace::ShowDrawingMenu);
        connect(drawingCanvas_, &DrawingCanvas::Changed, this, &DesktopWorkspace::SheetStateChanged);
        connect(drawingCanvas_, &DrawingCanvas::ToolChanged, this, &DesktopWorkspace::SheetStateChanged);
        connect(drawingCanvas_, &DrawingCanvas::Redrawn, this, &DesktopWorkspace::SheetRedrawn);
        if (byTouch_) {
            PlaceDrawingCanvas();
        }
    }
    drawingShown_ = show;
    if (drawingPage_) {
        drawingPage_->setVisible(show);
    }
    if (viewport_ && viewport_->parentWidget() == viewportHost_) {
        viewport_->setVisible(!show && !inSketch_);
    }
    viewCube_->setVisible(!show && !inSketch_);
    navBar_->setVisible(!show && !inSketch_);
    miniToolbar_->hide();
    for (auto* action : modelShortcuts_) {
        action->setEnabled(!show && !inSketch_);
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
}

void DesktopWorkspace::LeaveDrawing() {
    if (drawingShown_) {
        SelectRibbonTabByName(tr("3D Model"));
    }
}

std::shared_ptr<const drawing::Model> DesktopWorkspace::DrawingModel() {
    if (drawingModel_ && drawingModelId_ == session_.ContentId()) {
        return drawingModel_;
    }
    std::vector<drawing::ModelBody> bodies;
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
        bodies.push_back(std::move(part));
    }
    drawingModel_ = std::make_shared<drawing::Model>(std::move(bodies));
    drawingModelId_ = session_.ContentId();
    return drawingModel_;
}

drawing::DocumentInfo DesktopWorkspace::DrawingInfo() const {
    // The document does not know who drew it, and the program must not guess.
    drawing::DocumentInfo info{documentName_.toStdString(), activeMaterialName_.toStdString(),
                               QDate::currentDate().toString(Qt::ISODate).toStdString()};
    std::vector<double> volumes;
    for (const auto& body : session_.ListBodies()) {
        const std::string name = body.name.empty() ? body.id : body.name;
        std::size_t line = 0;
        while (line < info.parts.size() && !(info.parts[line].name == name && std::abs(volumes[line] - body.volume) <= 1.0e-6 * body.volume)) {
            ++line;
        }
        if (line == info.parts.size()) {
            info.parts.push_back({{}, PartNumber(body.id), name, info.material});
            volumes.push_back(body.volume);
        }
        info.parts[line].bodies.push_back(body.id);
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
}

void DesktopWorkspace::ShowDrawingMenu(const QPoint& at) {
    const int id = drawingCanvas_->Selected();
    QMenu menu;
    if (id != 0) {
        menu.addAction(tr("Edit..."), this, [this, id]() { OnEditDrawingItem(id); });
        menu.addAction(tr("Delete"), this, [this]() { drawingCanvas_->DeleteSelected(); });
        if (const auto* view = drawing::FindView(drawingCanvas_->CurrentSheet(), id); view && !view->pictorial) {
            menu.addSeparator();
            menu.addAction(tr("Projected View"), this, [this]() { drawingCanvas_->SetTool(DrawingCanvas::Tool::Projected); });
            menu.addAction(tr("Section"), this, [this]() { drawingCanvas_->SetTool(DrawingCanvas::Tool::Section); });
            menu.addAction(tr("Break"), this, [this]() { drawingCanvas_->SetTool(DrawingCanvas::Tool::Break); });
        }
    } else {
        menu.addAction(tr("Fit Sheet"), this, [this]() { drawingCanvas_->FitAll(); });
        menu.addAction(tr("Sheet Setup..."), this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnSheetSetup(); }); });
    }
    menu.exec(at);
}

// --- Panels ---

bool DesktopWorkspace::RequireBodiesToDraw() {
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
    if (!RequireBodiesToDraw()) {
        return;
    }
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto& model = drawingCanvas_->CurrentModel();
    const auto index = static_cast<std::size_t>(drawingCanvas_->SheetIndex());

    ParameterDialog panel(tr("Base View"), this);
    auto* side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
    auto* scale = AddScale(panel, tr("Automatic"));
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), true);
    auto* others = panel.AddCheck(QStringLiteral("otherViews"), tr("Top, side and isometric views too"),
                                  drawingCanvas_->CurrentSheet().views.empty());
    const auto build = [&](Drawing& drawing) {
        using Out = kernel::Result<bool>;
        Sheet& sheet = drawing.sheets[index];
        View view;
        view.frame = drawing::FrameOf(kSides[side->currentIndex()]);
        view.pictorial = side->currentIndex() == kIsometric;
        view.hiddenLines = hidden->isChecked();
        const auto typed = ScaleOf(scale);
        const bool isAutomatic = scale->currentText() == scale->itemText(0);
        if (!typed && !isAutomatic) {
            return Out::Failure(ScaleHelp().toStdString());
        }
        view.scale = typed.value_or(0.0);
        if (others->isChecked() && !view.pictorial) {
            return drawing::AddStandardViews(drawing, sheet, model, view);
        }
        if (isAutomatic) {
            view.scale = sheet.views.empty() ? drawing::SuggestScale(sheet, model, view.frame, false) : drawing::MainScale(sheet);
        }
        drawing::PlaceView(drawing, sheet, model, view, drawing::FreeCenter(sheet));
        return Out::Success(true);
    };
    const auto preview = [&]() {
        others->setEnabled(side->currentIndex() != kIsometric);
        Drawing next = drawing_.Get();
        const auto built = build(next);
        panel.SetMessage(built ? QString() : QString::fromStdString(built.error));
        drawingCanvas_->SetPreview(built ? std::optional(std::move(next)) : std::nullopt);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    panel.SetCheck([&]() {
        Drawing next = drawing_.Get();
        const auto built = build(next);
        return built ? QString() : QString::fromStdString(built.error);
    });
    preview();
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Base View"), [&](Drawing& drawing, Sheet&) { static_cast<void>(build(drawing)); });
        emit StatusMessage(tr("Drag a view to move it. Double-click it to change it."));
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
            } else {
                emit StatusMessage(tr("This table follows the model. Drag it to move it."));
            }
        }
    });
}

void DesktopWorkspace::EditDrawingView(int id) {
    const View old = *drawing::FindView(drawingCanvas_->CurrentSheet(), id);
    const auto& model = drawingCanvas_->CurrentModel();
    const bool hasParent = old.kind != ViewKind::Base;
    const bool isLettered = old.kind == ViewKind::Section || old.kind == ViewKind::Detail;

    ParameterDialog panel(tr("Edit View"), this);
    QComboBox* side = nullptr;
    if (!hasParent) {
        side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
        for (int i = 0; i < static_cast<int>(std::size(kSides)); ++i) {
            const auto frame = drawing::FrameOf(kSides[i]);
            const auto distance = [](const kernel::Vec3& a, const kernel::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); };
            if (distance(frame.right, old.frame.right) + distance(frame.up, old.frame.up) < 1.0e-6) {
                side->setCurrentIndex(i);
            }
        }
    }
    const int sideBefore = side ? side->currentIndex() : 0;
    const bool mayFollow = hasParent && old.kind != ViewKind::Detail;
    auto* scale = AddScale(panel, mayFollow ? tr("As its parent") : QString());
    if (mayFollow && old.scaleOfParent) {
        scale->setCurrentIndex(0);
    } else {
        scale->setCurrentText(QString::fromStdString(drawing::ScaleText(old.scale)));
    }
    QLineEdit* name = isLettered ? panel.AddText(QStringLiteral("name"), tr("Letter:"), QString::fromStdString(old.name)) : nullptr;
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), old.hiddenLines);
    auto* tangent = panel.AddCheck(QStringLiteral("tangentEdges"), tr("Edges between smooth faces"), old.tangentEdges);
    auto* marks = panel.AddCheck(QStringLiteral("centerMarks"), tr("Center marks and center lines"), old.centerMarks);
    const bool hasBreaks = std::any_of(old.breaks.begin(), old.breaks.end(), [](const drawing::ViewBreak& part) { return !part.ofParent; });
    auto* breaks = hasBreaks ? panel.AddCheck(QStringLiteral("breaks"), tr("Leave out what is between the break lines"), true) : nullptr;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        drawing::ChangeInPlace(drawing, sheet, Centers(model), [&]() {
            View& view = *drawing::FindView(sheet, id);
            if (side && side->currentIndex() != sideBefore) {
                view.frame = drawing::FrameOf(kSides[side->currentIndex()]);
                view.pictorial = side->currentIndex() == kIsometric;
            }
            view.scaleOfParent = mayFollow && scale->currentText() == scale->itemText(0);
            view.scale = ScaleOf(scale).value_or(view.scale);
            view.hiddenLines = hidden->isChecked();
            view.tangentEdges = tangent->isChecked();
            view.centerMarks = marks->isChecked();
            if (breaks && !breaks->isChecked()) {
                view.breaks.clear();
            }
            if (name && !name->text().trimmed().isEmpty()) {
                view.name = name->text().trimmed().toStdString();
            }
        });
    };
    const auto isScaleGood = [&]() { return ScaleOf(scale) || (mayFollow && scale->currentText() == scale->itemText(0)); };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next));
        panel.SetMessage(isScaleGood() ? QString() : ScaleHelp());
    });
    panel.SetCheck([&]() { return isScaleGood() ? QString() : ScaleHelp(); });
    drawingCanvas_->SetPreview(drawing_.Get()); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(tr("Edit View"), change);
    }
}

void DesktopWorkspace::EditDrawingDimension(int id) {
    const auto old = *drawing::FindDimension(drawingCanvas_->CurrentSheet(), id);
    ParameterDialog panel(tr("Edit Dimension"), this);
    auto* prefix = panel.AddText(QStringLiteral("prefix"), tr("Text before:"), QString::fromStdString(old.prefix));
    auto* suffix = panel.AddText(QStringLiteral("suffix"), tr("Text after:"), QString::fromStdString(old.suffix));
    auto* decimals = panel.AddCount(QStringLiteral("decimals"), tr("Decimals:"), old.decimals, 0, 6);
    auto* tolerance = panel.AddChoice(QStringLiteral("tolerance"), tr("Tolerance:"),
                                      {tr("None"), tr("Symmetric (±)"), tr("Upper and lower"), tr("Limits")});
    tolerance->setCurrentIndex(static_cast<int>(old.tolerance));
    const bool isAngle = old.kind == drawing::DimensionKind::Angle;
    const auto add = [&](const QString& name, const QString& label, double value) {
        return isAngle ? panel.AddAngle(name, label, value, -1000.0, 1000.0) : panel.AddLength(name, label, value, -1000.0, 1000.0);
    };
    auto* upper = add(QStringLiteral("upper"), tr("Upper:"), old.upper);
    auto* lower = add(QStringLiteral("lower"), tr("Lower:"), old.lower);
    const auto change = [&](Drawing&, Sheet& sheet) {
        auto& d = *drawing::FindDimension(sheet, id);
        d.prefix = prefix->text().toStdString();
        d.suffix = suffix->text().toStdString();
        d.decimals = decimals->value();
        d.tolerance = static_cast<ToleranceKind>(tolerance->currentIndex());
        d.upper = upper->value();
        d.lower = lower->value();
    };
    const auto show = [&]() {
        const auto kind = static_cast<ToleranceKind>(tolerance->currentIndex());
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
        const auto kind = static_cast<ToleranceKind>(tolerance->currentIndex());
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
    }
}

void DesktopWorkspace::EditDrawingNote(drawing::Note note) {
    ParameterDialog panel(note.id == 0 ? tr("Text") : tr("Edit Text"), this);
    auto* text = panel.AddLines(QStringLiteral("text"), tr("Text:"), QString::fromStdString(note.text));
    auto* height = panel.AddLength(QStringLiteral("height"), tr("Letter height:"), note.height, 1.0, 50.0);
    text->setFocus();
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        note.text = text->toPlainText().trimmed().toStdString();
        note.height = height->value();
        if (note.id == 0) {
            drawing::AddNote(drawing, sheet, note);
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
        emit StatusMessage(tr("The number comes from the parts list. Drag the balloon or its arrow to move it."));
        return;
    }
    const auto write = [](const QLineEdit* line) { return line->text().trimmed().toStdString(); };
    std::function<void()> read; // Takes the inputs over into `symbol`
    std::function<QString()> check = []() { return QString(); };
    QString title;
    std::optional<ParameterDialog> panel;
    const auto open = [&](const QString& name) {
        title = name;
        panel.emplace(name, this);
    };
    const auto text = [&](const char* name, const QString& label, const std::string& value) {
        return panel->AddText(QString::fromLatin1(name), label, QString::fromStdString(value));
    };
    if (auto* datum = std::get_if<drawing::Datum>(&symbol.sign)) {
        open(tr("Datum"));
        auto* letter = text("letter", tr("Letter:"), datum->letter);
        read = [=]() { datum->letter = write(letter); };
        check = [=]() { return letter->text().trimmed().isEmpty() ? tr("Write a letter.") : QString(); };
    } else if (auto* surface = std::get_if<drawing::SurfaceTexture>(&symbol.sign)) {
        open(tr("Surface Texture"));
        auto* process = panel->AddChoice(QStringLiteral("process"), tr("Material removal:"), {tr("Any"), tr("Required"), tr("Not allowed")});
        process->setCurrentIndex(static_cast<int>(surface->process));
        auto* value = text("value", tr("Roughness:"), surface->value);
        read = [=]() { *surface = {static_cast<drawing::SurfaceProcess>(process->currentIndex()), write(value)}; };
    } else if (auto* tolerance = std::get_if<drawing::GeometricTolerance>(&symbol.sign)) {
        open(tr("Geometric Tolerance"));
        auto* what = panel->AddChoice(QStringLiteral("characteristic"), tr("Limits:"),
                                      {tr("Straightness"), tr("Flatness"), tr("Roundness"), tr("Cylindricity"), tr("Profile of a line"),
                                       tr("Profile of a surface"), tr("Angularity"), tr("Perpendicularity"), tr("Parallelism"), tr("Position"),
                                       tr("Concentricity"), tr("Symmetry"), tr("Runout"), tr("Total runout")});
        what->setCurrentIndex(static_cast<int>(tolerance->characteristic));
        auto* round = panel->AddCheck(QStringLiteral("diameter"), tr("Round zone (Ø)"), tolerance->diameter);
        auto* value = text("value", tr("Tolerance:"), tolerance->value);
        std::array<QLineEdit*, 3> datums{};
        const std::array labels{tr("First datum:"), tr("Second datum:"), tr("Third datum:")};
        for (std::size_t i = 0; i < datums.size(); ++i) {
            datums[i] = panel->AddText(QStringLiteral("datum%1").arg(i + 1), labels[i],
                                       i < tolerance->datums.size() ? QString::fromStdString(tolerance->datums[i]) : QString());
        }
        panel->AddNote(QStringLiteral("modifierHelp"))->setText(tr("Write (M) or (L) after a value for a letter in a circle."));
        read = [=]() {
            *tolerance = {static_cast<drawing::Characteristic>(what->currentIndex()), round->isChecked(), write(value), {}};
            for (const auto* field : datums) {
                if (!field->text().trimmed().isEmpty()) {
                    tolerance->datums.push_back(write(field));
                }
            }
        };
        check = [=]() { return value->text().trimmed().isEmpty() ? tr("Write the tolerance first.") : QString(); };
    } else if (auto* weld = std::get_if<drawing::Weld>(&symbol.sign)) {
        open(tr("Weld Symbol"));
        auto* kind = panel->AddChoice(QStringLiteral("weld"), tr("Weld:"),
                                      {tr("Fillet"), tr("Square groove"), tr("V groove"), tr("Bevel groove"), tr("U groove"), tr("J groove")});
        kind->setCurrentIndex(static_cast<int>(weld->kind));
        auto* side = panel->AddChoice(QStringLiteral("side"), tr("Side:"), {tr("Arrow side"), tr("Other side"), tr("Both sides")});
        side->setCurrentIndex(static_cast<int>(weld->side));
        auto* size = text("size", tr("Size:"), weld->size);
        auto* length = text("length", tr("Length:"), weld->length);
        auto* tail = text("tail", tr("Process or note:"), weld->tail);
        auto* around = panel->AddCheck(QStringLiteral("allAround"), tr("All around"), weld->allAround);
        auto* onSite = panel->AddCheck(QStringLiteral("onSite"), tr("Welded on site"), weld->onSite);
        read = [=]() {
            *weld = {static_cast<drawing::WeldKind>(kind->currentIndex()), static_cast<drawing::WeldSide>(side->currentIndex()),
                     write(size), write(length), write(tail), around->isChecked(), onSite->isChecked()};
        };
    }
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        read();
        if (symbol.id == 0) {
            drawing::AddSymbol(drawing, sheet, symbol);
        } else {
            *drawing::FindSymbol(sheet, symbol.id) = symbol;
        }
    };
    const auto preview = [&]() {
        Drawing next = drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
        drawingCanvas_->SetPreview(std::move(next)); // Nothing else changes the sheet while the panel is open.
    };
    connect(&*panel, &ParameterDialog::ValueChanged, &*panel, preview);
    panel->SetCheck(check);
    preview();
    const bool accepted = panel->Run();
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        drawingCanvas_->Edit(title, change);
    }
}

// --- Tables ---

void DesktopWorkspace::OnPartsList() {
    if (!RequireBodies()) {
        return;
    }
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
    const auto& tables = drawingCanvas_->CurrentSheet().tables;
    const auto old = std::find_if(tables.begin(), tables.end(), [](const drawing::Table& table) { return table.kind == drawing::TableKind::Parts; });
    if (old != tables.end()) {
        drawingCanvas_->SelectItem(old->id);
        emit StatusMessage(tr("This sheet already has a parts list."));
        return;
    }
    int added = 0;
    drawingCanvas_->Edit(tr("Parts List"), [&](Drawing& drawing, Sheet& sheet) {
        const auto kind = drawing::TableKind::Parts;
        added = drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), 0, {}, {}});
    });
    drawingCanvas_->SelectItem(added);
    emit StatusMessage(tr("The list follows the model. Drag it to move it."));
}

void DesktopWorkspace::OnRevisionTable() {
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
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
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
    drawingCanvas_->Edit(tr("New Sheet"), [](Drawing& drawing, Sheet&) { drawing::AddSheet(drawing); });
    sheetTabs_->setCurrentIndex(sheetTabs_->count() - 1);
}

void DesktopWorkspace::OnDeleteSheet() {
    if (drawing_.Get().sheets.size() < 2) {
        return;
    }
    const auto index = drawingCanvas_->SheetIndex();
    drawingCanvas_->Edit(tr("Delete Sheet"), [index](Drawing& drawing, Sheet&) { drawing.sheets.erase(drawing.sheets.begin() + index); });
}

void DesktopWorkspace::OnSheetSetup() {
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
    const Drawing old = drawing_.Get();
    const Sheet& sheet = drawingCanvas_->CurrentSheet();
    const auto info = DrawingInfo();
    const auto& model = drawingCanvas_->CurrentModel();

    ParameterDialog panel(tr("Sheet Setup"), this);
    auto* name = panel.AddText(QStringLiteral("sheetName"), tr("Sheet name:"), QString::fromStdString(sheet.name));
    QStringList sizes;
    int current = -1;
    for (const auto& size : drawing::kSheetSizes) {
        if (std::abs(size.width - sheet.width) < 0.01 && std::abs(size.height - sheet.height) < 0.01) {
            current = static_cast<int>(sizes.size());
        }
        sizes << QString::fromLatin1(size.name);
    }
    auto* size = panel.AddChoice(QStringLiteral("sheetSize"), tr("Paper:"), sizes);
    size->setCurrentIndex(current);
    auto* projection = panel.AddChoice(QStringLiteral("projection"), tr("Projection:"),
                                       {tr("Third angle (ASME)"), tr("First angle (ISO)")});
    projection->setCurrentIndex(static_cast<int>(old.projection));
    const auto field = [&](const char* id, const QString& label, const std::string& value, const std::string& usual = {}) {
        auto* line = panel.AddText(QString::fromLatin1(id), label, QString::fromStdString(value));
        line->setPlaceholderText(QString::fromStdString(usual));
        return line;
    };
    auto* title = field("title", tr("Title:"), old.titleBlock.title, info.title);
    auto* number = field("number", tr("Drawing no.:"), old.titleBlock.number, info.title);
    auto* author = field("author", tr("Drawn by:"), old.titleBlock.author);
    auto* revision = field("revision", tr("Revision:"), old.titleBlock.revision);
    auto* date = field("date", tr("Date:"), old.titleBlock.date, info.date);
    std::vector<std::pair<std::string, QLineEdit*>> others;
    if (sheet.block) {
        for (const auto& own : drawing::ExtraFields(*sheet.block)) {
            const auto typed = old.titleBlock.more.find(own);
            const QString label = QString::fromStdString(own);
            others.emplace_back(own, panel.AddText(QStringLiteral("own") + label, tr("%1:").arg(label.left(1) + label.mid(1).toLower()),
                                                   typed == old.titleBlock.more.end() ? QString() : QString::fromStdString(typed->second)));
        }
    }

    const auto change = [&](Drawing& drawing, Sheet& shown) {
        if (!name->text().trimmed().isEmpty()) {
            shown.name = name->text().trimmed().toStdString();
        }
        drawing::SetProjection(drawing, static_cast<drawing::Projection>(projection->currentIndex()), Centers(model));
        if (size->currentIndex() >= 0) {
            const auto& paper = drawing::kSheetSizes[static_cast<std::size_t>(size->currentIndex())];
            drawing::ResizeSheet(shown, paper.width, paper.height);
        }
        drawing.titleBlock = {title->text().trimmed().toStdString(), number->text().trimmed().toStdString(),
                              author->text().trimmed().toStdString(), revision->text().trimmed().toStdString(),
                              date->text().trimmed().toStdString(), drawing.titleBlock.more};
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
        drawingCanvas_->Edit(tr("Sheet Setup"), change);
    }
}

// --- Export ---

void DesktopWorkspace::OnExportDrawing(bool dxf) {
    if (!RequireBodiesToDraw()) {
        return;
    }
    const QString kind = dxf ? QStringLiteral(".dxf") : QStringLiteral(".pdf");
    QString file = QFileDialog::getSaveFileName(this, dxf ? tr("Export Sheet as DXF") : tr("Export Drawing as PDF"),
                                                documentName_ + kind, dxf ? tr("DXF Files (*.dxf)") : tr("PDF Files (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    const auto model = DrawingModel();
    Drawing shown = drawing_.Get();
    const bool isEmpty = std::all_of(shown.sheets.begin(), shown.sheets.end(), [](const Sheet& sheet) { return sheet.views.empty(); });
    if (isEmpty) { // Nobody has made a drawing yet, so make a simple one.
        Sheet& sheet = shown.sheets.front();
        if (const auto made = drawing::AddStandardViews(shown, sheet, *model); !made) {
            Refuse(QString::fromStdString(made.error));
            return;
        }
        for (auto& dimension : drawing::OverallDimensions(sheet.views.front(), *model->Geometry(sheet, sheet.views.front()))) {
            drawing::AddDimension(shown, sheet, std::move(dimension));
        }
    }
    const std::size_t first = dxf && !isEmpty && drawingCanvas_ ? static_cast<std::size_t>(std::clamp(
                                                                      drawingCanvas_->SheetIndex(), 0, static_cast<int>(shown.sheets.size()) - 1))
                                                                : 0;
    const std::size_t last = dxf ? first + 1 : shown.sheets.size();
    std::vector<drawing::SheetGraphics> sheets;
    std::size_t lost = 0;
    std::string error;
    for (std::size_t i = first; i < last; ++i) {
        sheets.push_back(drawing::Compose(shown, i, *model, DrawingInfo()));
        lost += sheets.back().lost.size();
        if (error.empty() && !sheets.back().errors.empty()) {
            error = sheets.back().errors.front();
        }
    }
    const auto written = dxf ? drawing::ExportDxf(sheets.front(), ToPath(file)) : WriteSheetsPdf(sheets, file, documentName_);
    ReportFile(written, isEmpty ? tr("Exported a drawing with the standard views: %1").arg(file) : tr("Exported drawing: %1").arg(file));
    if (written && lost > 0) {
        Refuse(tr("The file is written, but %1 dimensions have lost their edges and show a question mark.").arg(lost));
    } else if (written && !error.empty()) {
        Refuse(tr("The file is written, but a view is missing. %1").arg(QString::fromStdString(error)));
    }
}

} // namespace spark3d::ui::desktop
