// The panels for views of a drawing.
#include "drawing_view_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "building_controller.hpp"
#include "drawing_body_choice.hpp"
#include "drawing_canvas.hpp"
#include "drawing_command_parts.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Drawing;
using drawing::Sheet;
using drawing::StandardView;
using drawing::View;
using drawing::ViewKind;

namespace {

constexpr StandardView kSides[] = {StandardView::Front, StandardView::Back, StandardView::Left, StandardView::Right,
                                   StandardView::Top, StandardView::Bottom, StandardView::Isometric};

constexpr int kIsometric = 6; // In kSides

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

} // namespace

void DrawingViewCommands::OnBaseView() {
    if (!workspace_.drawingFile_ && !workspace_.RequireBodiesToDraw()) {
        return;
    }
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    int source = 0;
    std::vector<QString> files;
    if (workspace_.drawingFile_) {
        files = workspace_.FilesToDraw();
        if (files.empty()) {
            files.push_back(workspace_.AskWhatToDraw());
            if (files.front().isEmpty()) {
                return;
            }
        }
        const auto first = workspace_.DrawnIdOf(files.front());
        if (!first) {
            workspace_.drawingFile_->latest.clear(); // Otherwise the same file would fail again and again.
            return;
        }
        source = *first;
    }
    const auto model = [this]() -> const drawing::Model& { return workspace_.drawingCanvas_->CurrentModel(); }; // Another file changes it.
    const auto index = static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex());

    ParameterDialog panel(tr("Base View"), &workspace_);
    QComboBox* file = nullptr;
    if (workspace_.drawingFile_) {
        file = panel.AddChoice(QStringLiteral("file"), tr("File:"), {});
        for (const auto& each : files) {
            file->addItem(QFileInfo(each).completeBaseName(), each);
            file->setItemData(file->count() - 1, QDir::toNativeSeparators(each), Qt::ToolTipRole);
        }
    }
    auto* another = file ? panel.AddButton(QStringLiteral("chooseFile"), tr("Another File...")) : nullptr;
    auto choices = workspace_.DrawingArrangements(source);
    auto* parts = AddArrangement(panel, choices, workspace_.ArrangementToStart(source));
    const auto showParts = [&]() { panel.SetShown(parts, choices.size() > 1 && workspace_.CountOfBodies(source) > 1); };
    showParts();
    BodyChoice only(panel, workspace_.DrawnBodies(source), {});
    auto* side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
    side->setCurrentIndex(workspace_.presentation_ ? kIsometric : 0);
    auto* scale = AddScale(panel, tr("Automatic"));
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), !workspace_.presentation_);
    auto* shaded = panel.AddCheck(QStringLiteral("shaded"), tr("Shaded"), false);
    auto* annotations = panel.AddCheck(QStringLiteral("annotations"), tr("Annotations of the model"), false);
    annotations->setToolTip(tr("Shows the sizes, notes and weld symbols that were put on the model, in the view that they face"));
    const auto showAnnotations = [&]() { panel.SetShown(annotations, !model().Annotations(source).empty()); };
    showAnnotations();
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
        view.annotations = annotations->isChecked();
        view.arrangement = choices[static_cast<std::size_t>(std::max(0, parts->currentIndex()))].second;
        view.source = source;
        view.bodies = only.Chosen();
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
    const auto taken = drawing::TakenAreas(workspace_.drawing_.Get(), index, model(), workspace_.DrawingInfo());
    const auto build = [&](Drawing& drawing, bool withNext) {
        using Out = kernel::Result<bool>;
        Sheet& sheet = drawing.sheets[index];
        const auto view = baseFor(sheet);
        if (!view) {
            return Out::Failure(ScaleHelp().toStdString());
        }
        if (only.IsMissing()) {
            return Out::Failure(BodyChoice::Help().toStdString());
        }
        if (workspace_.drawingFile_ && !drawing::FindSource(drawing, source)) {
            drawing.sources.push_back({source, workspace_.drawingFile_->models.at(source).file.toStdString()});
        }
        const auto& placing = *workspace_.drawingCanvas_->CurrentPlacing();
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
            options.unit = document::MillimetersIn(workspace_.Unit());
            drawing::DimensionViews(drawing, sheet, added, model(), options);
        }
        return Out::Success(true);
    };
    const auto preview = [&]() {
        Drawing next = workspace_.drawing_.Get();
        const auto built = build(next, true);
        panel.SetMessage(built ? QString() : QString::fromStdString(built.error));
        workspace_.drawingCanvas_->SetPreview(built ? std::optional(std::move(next)) : std::nullopt);
    };
    if (file) {
        const auto use = [&](int chosen) {
            const auto id = workspace_.DrawnIdOf(file->itemData(chosen).toString());
            if (!id) {
                const QSignalBlocker quiet(file); // The one before stays.
                file->setCurrentIndex(std::max(0, file->findData(workspace_.drawingFile_->models.at(source).file)));
                return;
            }
            source = *id;
            choices = workspace_.DrawingArrangements(source);
            {
                const QSignalBlocker quiet(parts);
                parts->clear();
                for (const auto& [text, arrangement] : choices) {
                    parts->addItem(text);
                    if (arrangement == workspace_.ArrangementToStart(source)) {
                        parts->setCurrentIndex(parts->count() - 1);
                    }
                }
            }
            showParts();
            only.SetBodies(workspace_.DrawnBodies(source), {});
            showAnnotations();
            workspace_.ClearError();
            preview();
        };
        connect(file, &QComboBox::currentIndexChanged, &panel, use);
        connect(another, &QPushButton::clicked, &panel, [&]() {
            const QString found = workspace_.AskWhatToDraw();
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
    connect(workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview); // The scale follows from the size of the views.
    connect(workspace_.drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel, preview);
    connect(workspace_.drawingCanvas_, &DrawingCanvas::BaseTurned, &panel, [&](const drawing::Frame& turned, bool pictorial) {
        frame = turned;
        isPictorial = pictorial;
        ShowSide(*side, frame);
        preview();
    });
    connect(workspace_.drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel, [&](bool isAccepted) { isAccepted ? panel.accept() : panel.reject(); });
    panel.SetCheck([&]() {
        Drawing next = workspace_.drawing_.Get();
        const auto built = build(next, false);
        return built ? QString() : QString::fromStdString(built.error);
    });
    const Sheet& sheet = workspace_.drawingCanvas_->CurrentSheet();
    View first = *baseFor(sheet);
    first.scale = drawing::ScaleWithRoom(first.scale, [&](double smaller) {
        Drawing trial = workspace_.drawing_.Get();
        first.scale = smaller;
        const int id = drawing::PlaceView(trial, trial.sheets[index], model(), first, drawing::FreeCenter(sheet, model(), first, taken));
        return drawing::HaveRoom(trial.sheets[index], model(), {id}, taken);
    });
    workspace_.drawingCanvas_->StartPlacing(workspace_.drawing_.Get().nextId, drawing::FreeCenter(sheet, model(), first, taken));
    preview();
    const bool accepted = panel.Run() && (!sizes->isChecked() || WaitForViews(model(), &workspace_)); // Only a finished view can be measured.
    if (accepted) {
        Drawing done = workspace_.drawing_.Get();
        static_cast<void>(build(done, false));
        workspace_.drawingCanvas_->StopPlacing();
        workspace_.drawingCanvas_->Edit(tr("Base View"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
        emit workspace_.StatusMessage(tr("Drag a view to move it. Double-click it to change it. Projected View adds more views."));
    } else {
        workspace_.drawingCanvas_->StopPlacing();
    }
}

void DrawingViewCommands::EditDrawingView(int id) {
    const View old = *drawing::FindView(workspace_.drawingCanvas_->CurrentSheet(), id);
    if (auto* building = old.building ? BuildingController::Of(workspace_) : nullptr) {
        building->EditDrawnView(id);
        return;
    }
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    const bool isDraft = old.kind == ViewKind::Draft;
    const bool hasParent = old.kind != ViewKind::Base && !isDraft;
    const bool isFlat = !old.flat.empty();
    const bool isLettered = old.kind == ViewKind::Section || old.kind == ViewKind::Detail;

    ParameterDialog panel(tr("Edit View"), &workspace_);
    QComboBox* side = nullptr;
    QComboBox* parts = nullptr;
    const int source = drawing::SourceOf(workspace_.drawingCanvas_->CurrentSheet(), old);
    const auto choices = workspace_.DrawingArrangements(source);
    if (!hasParent && !isFlat && !isDraft) {
        parts = AddArrangement(panel, choices, old.arrangement);
        panel.SetShown(parts, old.arrangement != 0 || (choices.size() > 1 && workspace_.CountOfBodies(source) > 1));
        side = panel.AddChoice(QStringLiteral("orientation"), tr("Orientation:"), SideNames());
        ShowSide(*side, old.frame);
    }
    drawing::Frame frame = old.frame;
    bool isPictorial = old.pictorial;
    const bool mayFollow = hasParent && old.kind != ViewKind::Detail;
    std::optional<BodyChoice> only;
    if (side) {
        only.emplace(panel, workspace_.DrawnBodies(source), old.bodies);
    }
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
    panel.SetShown(annotations, !isFlat && !isDraft && drawing::ArrangementOf(workspace_.drawingCanvas_->CurrentSheet(), old) == 0);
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
    const auto known = drawing::InfoOf(workspace_.drawingCanvas_->Info(), source);
    if ((old.kind == ViewKind::Section || !old.breakOuts.empty()) && workspace_.CountOfBodies(source) > 1) {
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
    const auto center = drawing::ToSheet(old, model.Geometry(workspace_.drawingCanvas_->CurrentSheet(), old)->Center());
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
            if (only && !only->IsMissing()) {
                view.bodies = only->Chosen();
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
        if (const auto& placing = workspace_.drawingCanvas_->CurrentPlacing()) {
            drawing::MoveView(sheet, id, {placing->base.u - center.u, placing->base.v - center.v});
            std::vector<int> added;
            PlaceBeside(drawing, sheet, model, id, *placing, withNext, added);
        }
    };
    const auto isScaleGood = [&]() { return ScaleOf(scale) || (mayFollow && scale->currentText() == scale->itemText(0)); };
    const auto problem = [&]() { return !isScaleGood() ? ScaleHelp() : only && only->IsMissing() ? BodyChoice::Help() : QString(); };
    const auto preview = [&]() {
        Drawing next = workspace_.drawing_.Get();
        change(next, next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())], true);
        workspace_.drawingCanvas_->SetPreview(std::move(next));
        panel.SetMessage(problem());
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
        connect(workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview);
        connect(workspace_.drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel, preview);
        connect(workspace_.drawingCanvas_, &DrawingCanvas::BaseTurned, &panel, [&](const drawing::Frame& turned, bool pictorial) {
            frame = turned;
            isPictorial = pictorial;
            ShowSide(*side, frame);
            preview();
        });
        connect(workspace_.drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel, [&](bool isAccepted) { isAccepted ? panel.accept() : panel.reject(); });
        workspace_.drawingCanvas_->StartPlacing(id, center);
    }
    panel.SetCheck(problem);
    preview(); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel.Run();
    Drawing done = workspace_.drawing_.Get();
    if (accepted) {
        change(done, done.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())], false);
    }
    workspace_.drawingCanvas_->StopPlacing();
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Edit View"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
    }
}

void DrawingViewCommands::EditBreakOut(int viewId, std::size_t index, drawing::BreakOut breakOut) {
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    const bool isNew = index >= drawing::FindView(workspace_.drawingCanvas_->CurrentSheet(), viewId)->breakOuts.size();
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
    ParameterDialog panel(isNew ? tr("Break Out") : tr("Edit Break-Out"), &workspace_);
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
        Drawing next = workspace_.drawing_.Get();
        auto& sheet = next.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())];
        if (drawing::IsUsable(breakOut)) {
            change(next, sheet);
        }
        const auto geometry = model.Geometry(sheet, *drawing::FindView(sheet, viewId));
        const QString message = drawing::IsUsable(breakOut) ? QString::fromStdString(geometry->error) : tr("The rounded outline crosses itself.");
        QString explained = tr("Measured from the front of the part.");
        if (message.isEmpty() && !breakOut.depth && index < geometry->breakOutDepths.size()) {
            const double middle = geometry->breakOutDepths[index];
            const double unit = workspace_.drawingCanvas_->Info().unit;
            explained = tr("The middle of the hole, or of the part, is %1 %2 from the front.").arg(QString::fromStdString(drawing::NumberText(middle / unit, unit > 1.0 ? 3 : 2)), unit > 1.0 ? tr("in") : tr("mm"));
            if (depth->value() == suggested) { // To start from when the user wants to type it
                const QSignalBlocker blocker(depth);
                depth->setValue(middle);
                suggested = depth->value();
            }
        }
        found->setText(explained);
        panel.SetMessage(message);
        workspace_.drawingCanvas_->SetPreview(std::move(next));
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    connect(workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview);
    panel.SetCheck([&]() { return drawing::IsUsable(breakOut) ? QString() : tr("The rounded outline crosses itself."); });
    preview();
    const bool accepted = panel.Run();
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted) {
        workspace_.drawingCanvas_->Edit(tr("Break Out"), change);
    }
}

} // namespace spark3d::ui::desktop
