// Draft and overlay views, automatic center lines, and the menus of the right mouse button on a sheet.

#include "drawing_view_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "workspace_commands.hpp"
#include "spark3d/drawing/arrange.hpp"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>

#include <algorithm>
#include <cmath>
#include <utility>

#ifdef SPARK3D_HAS_ASSEMBLY
#include "spark3d/assembly/constraint_types.hpp"
#include "spark3d/document/feature_params.hpp"
#endif

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Overlay;
using drawing::Sheet;
using drawing::View;
using drawing::ViewKind;
using Tool = DrawingCanvas::Tool;

// --- Draft views ---

void DrawingViewCommands::OnDraftView() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(Tool::Select);
    const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
    ParameterDialog panel(tr("Draft View"), &workspace_);
    auto* scale = AddScale(panel, {});
    scale->setCurrentText(QString::fromStdString(drawing::ScaleText(sheet.views.empty() ? 1.0 : drawing::MainScale(sheet))));
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name of the view:"), {});
    auto* label = panel.AddCheck(QStringLiteral("label"), tr("Name on the sheet"), false);
    panel.AddNote(QStringLiteral("draftHelp"))->setText(tr("What you draw inside its frame belongs to the view, at this scale. Dimensions measure it."));
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    View view;
    view.kind = ViewKind::Draft;
    const auto place = drawing::FreeCenter(sheet, model, view, drawing::TakenAreas(workspace_.drawing_.Get(), static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex()), model, workspace_.DrawingInfo()));
    int added = 0;
    const auto change = [&](Drawing& drawing, Sheet& on) {
        view.scale = ScaleOf(scale).value_or(view.scale);
        view.name = name->text().trimmed().toStdString();
        view.showLabel = label->isChecked() && !view.name.empty();
        added = drawing::PlaceView(drawing, on, model, view, place);
    };
    panel.SetCheck([&]() { return ScaleOf(scale) ? QString() : ScaleHelp(); });
    if (workspace_.RunDrawingPanel(panel, tr("Draft View"), change, [&]() { panel.SetMessage(ScaleOf(scale) ? QString() : ScaleHelp()); })) {
        workspace_.drawingCanvas_->SelectItem(added);
        emit workspace_.StatusMessage(tr("Draw in the frame with Line, Rectangle, Circle or Arc."));
    }
}

// --- Overlay views ---

std::vector<OverlayChoice> DrawingViewCommands::OverlayChoices(int source) const {
    if (workspace_.drawingFile_) {
        const auto drawn = workspace_.drawingFile_->models.find(source);
        return drawn == workspace_.drawingFile_->models.end() ? std::vector<OverlayChoice>{} : drawn->second.overlays;
    }
    std::vector<OverlayChoice> choices;
    if (workspace_.session_.ListBodies().size() > 1) {
        for (const auto& [name, id] : workspace_.DrawingArrangements()) {
            choices.push_back({name, {Overlay::Kind::Arrangement, id}});
        }
    }
    if (workspace_.presentation_) {
        return choices; // Its model belongs to another file.
    }
#ifdef SPARK3D_HAS_ASSEMBLY
    const auto joints = workspace_.session_.GetAssemblyState().joints;
    for (const auto& feature : workspace_.session_.ListFeatures()) {
        const auto position = joints.find(feature.id);
        const auto kind = feature.parameters.find(document::param::kKind);
        if (position == joints.end() || kind == feature.parameters.end()) {
            continue;
        }
        const auto joint = static_cast<assembly::ConstraintKind>(static_cast<int>(kind->second));
        const QString name = QString::fromStdString(feature.name);
        if (assembly::CanTurn(joint)) {
            choices.push_back({tr("Turn %1").arg(name), {Overlay::Kind::Turn, 0, feature.id, position->second.turnDeg}});
        }
        if (assembly::CanSlide(joint)) {
            choices.push_back({tr("Slide %1").arg(name), {Overlay::Kind::Slide, 0, feature.id, position->second.slide}});
        }
    }
#endif
    for (const auto& p : workspace_.session_.ListGlobalParameters()) {
        choices.push_back({tr("Parameter %1").arg(QString::fromStdString(p.name)), {Overlay::Kind::Parameter, 0, p.name, p.value}});
    }
    return choices;
}

void DrawingViewCommands::OnOverlayView(int id) {
    const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
    const auto* chosen = drawing::FindView(sheet, id);
    if (!chosen) {
        return;
    }
    const View old = *chosen;
    const int arrangement = drawing::ArrangementOf(sheet, old);
    auto choices = OverlayChoices(drawing::SourceOf(sheet, old));
    std::erase_if(choices, [&](const OverlayChoice& each) { return each.now.kind == Overlay::Kind::Arrangement && each.now.arrangement == arrangement; });
    if (choices.empty()) {
        workspace_.Refuse(tr("Nothing in this model can move. An overlay needs an assembly with a joint, an exploded view or a parameter."));
        return;
    }
    ParameterDialog panel(tr("Overlay View"), &workspace_);
    QStringList names;
    for (const auto& each : choices) {
        names << each.name;
    }
    auto* what = panel.AddChoice(QStringLiteral("overlay"), tr("Position:"), names);
    // A joint is what an overlay is for.
    const auto joint = std::find_if(choices.begin(), choices.end(), [](const OverlayChoice& each) { return each.now.kind == Overlay::Kind::Turn || each.now.kind == Overlay::Kind::Slide; });
    what->setCurrentIndex(joint == choices.end() ? 0 : static_cast<int>(joint - choices.begin()));
    constexpr double kMost = 1.0e6;
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Angle:"), 0.0, -kMost, kMost);
    auto* distance = panel.AddLength(QStringLiteral("distance"), tr("Distance:"), 0.0, -kMost, kMost);
    auto* value = panel.AddNumber(QStringLiteral("value"), tr("Value:"), {}, 0.0, -kMost, kMost);
    auto* now = panel.AddNote(QStringLiteral("overlayNow"));
    const auto current = [&]() -> const OverlayChoice& { return choices[static_cast<std::size_t>(std::max(0, what->currentIndex()))]; };
    const auto start = [&]() {
        const auto& overlay = current().now;
        const QSignalBlocker quietAngle(angle);
        const QSignalBlocker quietDistance(distance);
        const QSignalBlocker quietValue(value);
        // Somewhere else than now, so that there is something to see at once.
        angle->setValue(overlay.value + 30.0);
        distance->setValue(overlay.value + 10.0);
        value->setValue(overlay.value == 0.0 ? 10.0 : overlay.value * 1.25);
    };
    start();
    connect(what, &QComboBox::currentIndexChanged, &panel, start);
    const auto built = [&]() {
        Overlay overlay = current().now;
        overlay.value = overlay.kind == Overlay::Kind::Turn ? angle->value() : overlay.kind == Overlay::Kind::Slide ? distance->value()
                                                                          : overlay.kind == Overlay::Kind::Parameter ? value->value()
                                                                                                                     : 0.0;
        return overlay;
    };
    const auto change = [&](Drawing&, Sheet& on) { drawing::FindView(on, id)->overlays.push_back(built()); };
    const auto problem = [&]() {
        View trial = old;
        trial.overlays = {built()};
        return QString::fromStdString(workspace_.drawingCanvas_->CurrentModel().Geometry(workspace_.drawingCanvas_->CurrentSheet(), trial)->overlayError);
    };
    const auto show = [&]() {
        const auto kind = current().now.kind;
        panel.SetShown(angle, kind == Overlay::Kind::Turn);
        panel.SetShown(distance, kind == Overlay::Kind::Slide);
        panel.SetShown(value, kind == Overlay::Kind::Parameter);
        now->setText(kind == Overlay::Kind::Arrangement ? tr("The parts that stand elsewhere there are drawn in thin lines with dashes and dots.")
                                                        : tr("In the model it is %1. The parts that move are drawn in thin lines with dashes and dots.")
                                                              .arg(kind == Overlay::Kind::Turn       ? angle->textFromValue(current().now.value) + angle->suffix()
                                                                   : kind == Overlay::Kind::Slide ? distance->textFromValue(current().now.value) + distance->suffix()
                                                                                                  : value->textFromValue(current().now.value)));
        panel.SetMessage(problem());
    };
    connect(workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, show);
    panel.SetCheck(problem);
    if (workspace_.RunDrawingPanel(panel, tr("Overlay View"), change, show)) {
        workspace_.drawingCanvas_->SelectItem(id);
    }
}

// --- Automatic center lines ---

void DrawingViewCommands::OnAutoCenters() {
    workspace_.GoToSheet();
    const auto views = workspace_.ViewsToChange();
    if (views.empty()) {
        workspace_.Refuse(tr("Put a straight view on the sheet first."));
        return;
    }
    const auto& first = *drawing::FindView(workspace_.drawingCanvas_->CurrentSheet(), views.front());
    const bool isOn = first.centerMarks;
    const auto old = first.centers;
    ParameterDialog panel(tr("Automatic Center Lines"), &workspace_);
    auto* marks = panel.AddCheck(QStringLiteral("marks"), tr("Circles seen from the front"), isOn && old.marks);
    auto* lines = panel.AddCheck(QStringLiteral("lines"), tr("Round faces seen from the side"), isOn && old.lines);
    auto* arcs = panel.AddCheck(QStringLiteral("arcs"), tr("Rounded corners"), isOn && old.arcs);
    auto* patterns = panel.AddCheck(QStringLiteral("patterns"), tr("Circles through holes at even distances"), isOn && old.patterns);
    auto* smallest = panel.AddLength(QStringLiteral("smallest"), tr("Smallest radius:"), old.smallest, 0.0, 1.0e6);
    auto* largest = panel.AddLength(QStringLiteral("largest"), tr("Largest radius:"), old.largest, 0.0, 1.0e6);
    panel.AddNote(QStringLiteral("whichViews"))
        ->setText(views.size() > 1 ? tr("This changes all %1 straight views. Select one first to change only that. A largest radius of 0 means no limit.").arg(views.size())
                                   : tr("This changes the selected view. A largest radius of 0 means no limit."));
    const auto change = [&](Drawing&, Sheet& sheet) {
        const drawing::CenterOptions options{marks->isChecked(), lines->isChecked(), arcs->isChecked(), patterns->isChecked(), smallest->value(), largest->value()};
        for (const int id : views) {
            auto& view = *drawing::FindView(sheet, id);
            view.centers = options;
            view.centerMarks = options.marks || options.lines || options.arcs || options.patterns;
        }
    };
    const auto problem = [&]() { return largest->value() > 0.0 && largest->value() < smallest->value() ? tr("The largest radius is smaller than the smallest one.") : QString(); };
    panel.SetCheck(problem);
    static_cast<void>(workspace_.RunDrawingPanel(panel, tr("Automatic Center Lines"), change, [&]() { panel.SetMessage(problem()); }));
}

// --- Menus ---

void DrawingViewCommands::OnFreeView(int id, bool isFree) {
    workspace_.drawingCanvas_->Edit(isFree ? tr("Break Alignment") : tr("Restore Alignment"), [&](Drawing& drawing, Sheet& sheet) {
        drawing::FindView(sheet, id)->isFree = isFree;
        drawing::UpdateDependents(drawing, sheet);
    });
}

void DrawingViewCommands::ShowDrawingToolMenu(const QPoint& at) {
    QMenu menu;
    if (workspace_.drawingCanvas_->CanFinishCuttingLine()) {
        menu.addAction(tr("Continue"), this, [this]() { workspace_.drawingCanvas_->FinishCuttingLine(); });
        menu.addAction(tr("Back"), this, [this]() { workspace_.drawingCanvas_->Cancel(); });
    } else {
        auto* shapes = new QActionGroup(&menu);
        for (const bool isRectangle : {false, true}) {
            auto* shape = menu.addAction(isRectangle ? tr("Rectangle") : tr("Circle"), this, [this, isRectangle]() { workspace_.drawingCanvas_->SetRectangularDetails(isRectangle); });
            shape->setCheckable(true);
            shape->setChecked(workspace_.drawingCanvas_->HasRectangularDetails() == isRectangle);
            shapes->addAction(shape);
        }
    }
    menu.addSeparator();
    menu.addAction(tr("Cancel"), this, [this]() { workspace_.drawingCanvas_->SetTool(Tool::Select); });
    menu.exec(at);
}

void DrawingViewCommands::AddViewSwitches(QMenu& menu, int id, const drawing::View* view, bool isFolded) {
    const auto toggle = [&](const QString& text, bool View::*what) {
        auto* action = menu.addAction(text, this, [this, id, text, what]() {
            workspace_.drawingCanvas_->Edit(text, [&](Drawing&, Sheet& on) {
                auto& changed = *drawing::FindView(on, id);
                changed.*what = !(changed.*what);
            });
        });
        action->setCheckable(true);
        action->setChecked(view->*what);
    };
    if (isFolded) {
        toggle(tr("Hidden Lines"), &View::hiddenLines);
        toggle(tr("Shaded"), &View::shaded);
        toggle(tr("Edges Between Smooth Faces"), &View::tangentEdges);
        toggle(tr("Thread Lines"), &View::threads);
        auto unfolded = *view;
        unfolded.cutUnfolds = true;
        if (drawing::IsUnfolded(unfolded)) {
            toggle(tr("Slanted Parts Turned Flat"), &View::cutUnfolds);
        }
    }
    if (!view->pictorial) {
        toggle(tr("Center Marks and Lines"), &View::centerMarks);
    }
    if (view->parent != 0 && view->kind != ViewKind::Detail && !view->pictorial) {
        menu.addSeparator();
        menu.addAction(view->isFree ? tr("Restore Alignment") : tr("Break Alignment"), this,
                       [this, id, isFree = !view->isFree]() { OnFreeView(id, isFree); });
    }
}

void DrawingViewCommands::ShowDrawingMenu(const QPoint& at) {
    const int id = workspace_.drawingCanvas_->Selected();
    const auto& sheet = workspace_.drawingCanvas_->CurrentSheet();
    QMenu menu;
    const auto tool = [this](QMenu& in, const QString& text, Tool which) {
        in.addAction(text, this, [this, which]() { workspace_.drawingCanvas_->SetTool(which); });
    };
    const auto command = [this](QMenu& in, const QString& text, auto run) {
        return in.addAction(text, this, [this, run]() { ParameterDialog::RunCommand(&workspace_, run); });
    };
    if (id == 0) {
        command(menu, tr("Base View..."), [this]() { OnBaseView(); });
        command(menu, tr("Draft View..."), [this]() { OnDraftView(); });
        menu.addSeparator();
        if (!sheet.views.empty()) {
            tool(menu, tr("Dimension"), Tool::Dimension);
            command(menu, tr("Automatic Center Lines..."), [this]() { OnAutoCenters(); });
        }
        tool(menu, tr("Text"), Tool::Text);
        menu.addSeparator();
        menu.addAction(tr("Fit Sheet"), this, [this]() { workspace_.drawingCanvas_->FitAll(); });
        command(menu, tr("New Sheet"), [this]() { workspace_.commands_->sheets.OnNewSheet(); });
        command(menu, tr("Edit Sheet..."), [this]() { workspace_.commands_->sheets.OnEditSheet(); });
        command(menu, tr("Sheet Setup..."), [this]() { workspace_.commands_->sheets.OnSheetSetup(); });
        command(menu, tr("Delete Sheet"), [this]() { workspace_.commands_->sheets.OnDeleteSheet(); })->setEnabled(workspace_.drawing_.Get().sheets.size() > 1);
        menu.exec(at);
        return;
    }
    menu.addAction(tr("Edit..."), this, [this, id]() { workspace_.commands_->items.OnEditDrawingItem(id); });
    menu.addAction(tr("Delete"), this, [this]() { workspace_.drawingCanvas_->DeleteSelected(); });
    workspace_.commands_->styles.AddLookMenus(menu, id);
    if (drawing::FindDimension(sheet, id)) {
        menu.addSeparator();
        command(menu, tr("Arrange Dimensions"), [this]() { workspace_.commands_->items.OnArrangeDimensions(); });
    }
    const auto* view = drawing::FindView(sheet, id);
    if (view && view->kind == ViewKind::Draft) {
        menu.addSeparator();
        for (const auto& [text, which] : {std::pair{tr("Line"), Tool::SheetLine}, std::pair{tr("Rectangle"), Tool::SheetRectangle}, std::pair{tr("Circle"), Tool::SheetCircle},
                                          std::pair{tr("Arc"), Tool::SheetArc}, std::pair{tr("Dimension"), Tool::Dimension}}) {
            tool(menu, text, which);
        }
    } else if (view) {
        const bool isFolded = view->flat.empty();
        const bool isWhole = isFolded && view->kind != ViewKind::Detail;
        if (const auto* source = drawing::FindSource(workspace_.drawing_.Get(), drawing::SourceOf(sheet, *view)); source && workspace_.drawingFile_) {
            command(menu, tr("Open Model"), [this, file = QString::fromStdString(source->file)]() { workspace_.OpenInTab(file); });
        }
        menu.addSeparator();
        auto* create = menu.addMenu(tr("Create View"));
        if (drawing::HasSides(*view)) {
            tool(*create, tr("Projected View"), Tool::Projected);
            tool(*create, tr("Auxiliary View"), Tool::Auxiliary);
            tool(*create, tr("Section"), Tool::Section);
        }
        tool(*create, tr("Detail"), Tool::Detail);
        if (isWhole && view->kind != ViewKind::Section) {
            tool(*create, tr("Overlay..."), Tool::Overlay);
        }
        if (!view->pictorial) {
            auto* modify = menu.addMenu(tr("Modify View"));
            tool(*modify, tr("Break"), Tool::Break);
            tool(*modify, tr("Crop"), Tool::Crop);
            if (isWhole) {
                tool(*modify, tr("Slice"), Tool::Slice);
                tool(*modify, tr("Break Out"), Tool::BreakOut);
            }
            for (std::size_t i = 0; i < view->breakOuts.size(); ++i) {
                command(*modify, view->breakOuts.size() > 1 ? tr("Edit Break-Out %1...").arg(i + 1) : tr("Edit Break-Out..."),
                        [this, id, i, breakOut = view->breakOuts[i]]() { EditBreakOut(id, i, breakOut); });
            }
            auto* annotate = menu.addMenu(tr("Annotate"));
            tool(*annotate, tr("Dimension"), Tool::Dimension);
            command(*annotate, tr("Automatic Dimensions..."), [this]() { workspace_.commands_->items.OnAutoDimension(); });
            command(*annotate, tr("Retrieve Model Dimensions..."), [this]() { workspace_.commands_->items.OnRetrieveDimensions(); });
            command(*annotate, tr("Automatic Center Lines..."), [this]() { OnAutoCenters(); });
        }
        menu.addSeparator();
        AddViewSwitches(menu, id, view, isFolded);
    }
    menu.exec(at);
}

void DrawingViewCommands::OnFlatView() {
    if (!workspace_.RequireBodiesToDraw()) {
        return;
    }
    const auto model = workspace_.DrawingModel();
    std::vector<drawing::FlatSheet> flats; // Of all files that the drawing shows
    std::vector<int> sources;
    for (const int id : workspace_.DrawnIds()) {
        const auto& own = model->Flats(id);
        flats.insert(flats.end(), own.begin(), own.end());
        sources.insert(sources.end(), own.size(), id);
    }
    if (flats.empty()) {
        workspace_.Refuse(tr("The model has no sheet metal part that can be unfolded. Make one in the Sheet Metal tab first."));
        return;
    }
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);

    ParameterDialog panel(tr("Flat Pattern"), &workspace_);
    QStringList names;
    int current = 0;
    for (std::size_t i = 0; workspace_.drawingFile_ && i < flats.size(); ++i) {
        const auto& drawn = workspace_.drawingFile_->models.at(sources[i]);
        const auto body = std::find_if(drawn.bodies.begin(), drawn.bodies.end(), [&](const auto& each) { return each.id == flats[i].body; });
        names << QFileInfo(drawn.file).completeBaseName() + QStringLiteral(": ") + body->name;
    }
    for (const auto& flat : flats) {
        for (const auto& body : workspace_.session_.ListBodies()) {
            if (body.id == flat.body) {
                current = !workspace_.selectedItems_.empty() && workspace_.selectedItems_.back().bodyId == body.id ? static_cast<int>(names.size()) : current;
                names << QString::fromStdString(body.name.empty() ? body.id : body.name);
            }
        }
    }
    auto* part = panel.AddChoice(QStringLiteral("part"), tr("Part:"), names);
    part->setCurrentIndex(current);
    panel.SetShown(part, names.size() > 1);
    auto* scale = AddScale(panel, tr("Automatic"));
    auto* notes = panel.AddCheck(QStringLiteral("bendNotes"), tr("Angle and radius at each bend"), true);
    auto* table = panel.AddCheck(QStringLiteral("bendTable"), tr("Bend table"), true);
    auto* sizes = panel.AddCheck(QStringLiteral("dimensions"), tr("Overall dimensions"), true);
    int added = 0;
    const auto index = static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex());
    const auto info = workspace_.DrawingInfo();
    const auto taken = drawing::TakenAreas(workspace_.drawing_.Get(), index, *model, info);
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        const auto& flat = flats[static_cast<std::size_t>(std::max(0, part->currentIndex()))];
        View view;
        view.frame = drawing::FrameOf(drawing::StandardView::Top);
        view.flat = flat.body;
        view.source = sources[static_cast<std::size_t>(std::max(0, part->currentIndex()))];
        view.showLabel = true;
        view.centerMarks = true;
        view.bendNotes = notes->isChecked();
        const auto geometry = model->Geometry(sheet, view);
        view.scale = ScaleOf(scale).value_or(0.0);
        if (view.scale <= 0.0) {
            const double room = sheet.views.empty() ? 0.6 : 0.4;
            view.scale = drawing::kScales.back();
            for (const double usual : drawing::kScales) { // From large to small
                if ((geometry->high.u - geometry->low.u) * usual < room * sheet.width && (geometry->high.v - geometry->low.v) * usual < room * sheet.height) {
                    view.scale = usual;
                    break;
                }
            }
        }
        added = drawing::PlaceView(drawing, sheet, *model, view, drawing::FreeCenter(sheet, *model, view, taken));
        if (sizes->isChecked()) {
            for (auto& dimension : drawing::OverallDimensions(*drawing::FindView(std::as_const(sheet), added), *geometry)) {
                drawing::AddDimension(drawing, sheet, std::move(dimension));
            }
        }
        if (table->isChecked() && !flat.bends.empty()) {
            const auto kind = drawing::TableKind::Bends;
            const int list = drawing::AddTable(drawing, sheet, {0, kind, drawing::TablePlace(sheet, kind), added, {}, {}});
            drawing::MoveToFreePlace(drawing, index, list, *model, info);
        }
    };
    const auto isScaleGood = [&]() { return ScaleOf(scale) || scale->currentText() == scale->itemText(0); };
    panel.SetCheck([&]() { return isScaleGood() ? QString() : ScaleHelp(); });
    if (workspace_.RunDrawingPanel(panel, tr("Flat Pattern"), change, [&]() { panel.SetMessage(isScaleGood() ? QString() : ScaleHelp()); })) {
        workspace_.drawingCanvas_->SelectItem(added);
        emit workspace_.StatusMessage(tr("The flat pattern follows the part. Drag it or its table to move them."));
    }
}

} // namespace spark3d::ui::desktop
