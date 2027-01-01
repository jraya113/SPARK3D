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

/// The panel of a base view
class BaseViewPanel {
public:
    BaseViewPanel(DrawingViewCommands& workspace, int source, std::vector<QString>& files) : workspace_(workspace), source_(source), files_(files) {}

    void Run();

private:
    /// Another file changes it.
    const drawing::Model& TheModel();
    void BuildPanel();
    void ShowParts();
    void ShowAnnotations();
    /// Nothing when the scale cannot be read.
    std::optional<View> BaseFor(const Sheet& sheet);
    kernel::Result<bool> Build(Drawing& drawing, bool withNext);
    void Preview();
    void ConnectFile();
    void Use(int chosen);
    void OnAnother();

    DrawingViewCommands& workspace_;
    int source_;
    std::vector<QString>& files_;
    std::size_t index_ = 0;
    ParameterDialog panel_{DrawingViewCommands::tr("Base View"), &workspace_.workspace_};
    QComboBox* file_ = nullptr;
    QPushButton* another_ = nullptr;
    std::vector<std::pair<QString, int>> choices_;
    QComboBox* parts_ = nullptr;
    BodyChoice only_{panel_, workspace_.workspace_.DrawnBodies(source_), {}};
    QComboBox* side_ = nullptr;
    QComboBox* scale_ = nullptr;
    QCheckBox* hidden_ = nullptr;
    QCheckBox* shaded_ = nullptr;
    QCheckBox* annotations_ = nullptr;
    QCheckBox* sizes_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* label_ = nullptr;
    drawing::Frame frame_;
    bool isPictorial_ = false;
    std::vector<drawing::Area> taken_;
};

void BaseViewPanel::Run() {
    index_ = static_cast<std::size_t>(workspace_.workspace_.drawingCanvas_->SheetIndex());

    BuildPanel();

    taken_ = drawing::TakenAreas(workspace_.workspace_.drawing_.Get(), index_, TheModel(), workspace_.workspace_.DrawingInfo());
    ConnectFile();
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Preview(); });
    QObject::connect(side_, &QComboBox::currentIndexChanged, &panel_, [&](int chosen) {
        if (chosen >= 0 && chosen < static_cast<int>(std::size(kSides))) {
            frame_ = drawing::FrameOf(kSides[chosen]);
            isPictorial_ = chosen == kIsometric;
            Preview();
        }
    });
    QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel_,
                     [this]() { Preview(); }); // The scale follows from the size of the views.
    QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel_, [this]() { Preview(); });
    QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::BaseTurned, &panel_, [&](const drawing::Frame& turned, bool pictorial) {
        frame_ = turned;
        isPictorial_ = pictorial;
        ShowSide(*side_, frame_);
        Preview();
    });
    QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel_,
                     [&](bool isAccepted) { isAccepted ? panel_.accept() : panel_.reject(); });
    panel_.SetCheck([&]() {
        Drawing next = workspace_.workspace_.drawing_.Get();
        const auto built = Build(next, false);
        return built ? QString() : QString::fromStdString(built.error);
    });
    const Sheet& sheet = workspace_.workspace_.drawingCanvas_->CurrentSheet();
    View first = *BaseFor(sheet);
    first.scale = drawing::ScaleWithRoom(first.scale, [&](double smaller) {
        Drawing trial = workspace_.workspace_.drawing_.Get();
        first.scale = smaller;
        const int id = drawing::PlaceView(trial, trial.sheets[index_], TheModel(), first, drawing::FreeCenter(sheet, TheModel(), first, taken_));
        return drawing::HaveRoom(trial.sheets[index_], TheModel(), {id}, taken_);
    });
    workspace_.workspace_.drawingCanvas_->StartPlacing(workspace_.workspace_.drawing_.Get().nextId,
                                                       drawing::FreeCenter(sheet, TheModel(), first, taken_));
    Preview();
    const bool accepted =
        panel_.Run() &&
        (!sizes_->isChecked() || WaitForViews(TheModel(), &workspace_.workspace_)); // Only a finished view can be measured.
    if (accepted) {
        Drawing done = workspace_.workspace_.drawing_.Get();
        static_cast<void>(Build(done, false));
        workspace_.workspace_.drawingCanvas_->StopPlacing();
        workspace_.workspace_.drawingCanvas_->Edit(DrawingViewCommands::tr("Base View"),
                                                   [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
        emit workspace_.workspace_.StatusMessage(
            DrawingViewCommands::tr("Drag a view to move it. Double-click it to change it. Projected View adds more views."));
    } else {
        workspace_.workspace_.drawingCanvas_->StopPlacing();
    }
}

const drawing::Model& BaseViewPanel::TheModel() {
    return workspace_.workspace_.drawingCanvas_->CurrentModel();
}

void BaseViewPanel::BuildPanel() {
    if (workspace_.workspace_.drawingFile_) {
        file_ = panel_.AddChoice(QStringLiteral("file"), DrawingViewCommands::tr("File:"), {});
        for (const auto& each : files_) {
            file_->addItem(QFileInfo(each).completeBaseName(), each);
            file_->setItemData(file_->count() - 1, QDir::toNativeSeparators(each), Qt::ToolTipRole);
        }
    }
    another_ = file_ ? panel_.AddButton(QStringLiteral("chooseFile"), DrawingViewCommands::tr("Another File...")) : nullptr;
    choices_ = workspace_.workspace_.DrawingArrangements(source_);
    parts_ = AddArrangement(panel_, choices_, workspace_.workspace_.ArrangementToStart(source_));
    ShowParts();
    side_ = panel_.AddChoice(QStringLiteral("orientation"), DrawingViewCommands::tr("Orientation:"), SideNames());
    side_->setCurrentIndex(workspace_.workspace_.presentation_ ? kIsometric : 0);
    scale_ = AddScale(panel_, DrawingViewCommands::tr("Automatic"));
    hidden_ = panel_.AddCheck(QStringLiteral("hiddenLines"), DrawingViewCommands::tr("Hidden lines"), !workspace_.workspace_.presentation_);
    shaded_ = panel_.AddCheck(QStringLiteral("shaded"), DrawingViewCommands::tr("Shaded"), false);
    annotations_ = panel_.AddCheck(QStringLiteral("annotations"), DrawingViewCommands::tr("Annotations of the model"), false);
    annotations_->setToolTip(DrawingViewCommands::tr(
        "Shows the sizes, notes and weld symbols that were put on the model, in the view that they face"));
    ShowAnnotations();
    sizes_ = panel_.AddCheck(QStringLiteral("dimensions"), DrawingViewCommands::tr("Dimensions"), false);
    name_ = panel_.AddText(QStringLiteral("name"), DrawingViewCommands::tr("Name of the view:"), {});
    label_ = panel_.AddCheck(QStringLiteral("label"), DrawingViewCommands::tr("Name on the sheet"), false);
    panel_.AddNote(QStringLiteral("placingHelp"))->setText(PlacingHelp());
    frame_ = drawing::FrameOf(kSides[side_->currentIndex()]);
    isPictorial_ = side_->currentIndex() == kIsometric;
}

void BaseViewPanel::ShowParts() {
    panel_.SetShown(parts_, choices_.size() > 1 && workspace_.workspace_.CountOfBodies(source_) > 1);
}

void BaseViewPanel::ShowAnnotations() {
    panel_.SetShown(annotations_, !TheModel().Annotations(source_).empty());
}

std::optional<View> BaseViewPanel::BaseFor(const Sheet& sheet) {
    View view;
    view.frame = frame_;
    view.pictorial = isPictorial_;
    view.hiddenLines = hidden_->isChecked();
    view.shaded = shaded_->isChecked();
    view.annotations = annotations_->isChecked();
    view.arrangement = choices_[static_cast<std::size_t>(std::max(0, parts_->currentIndex()))].second;
    view.source = source_;
    view.bodies = only_.Chosen();
    view.name = name_->text().trimmed().toStdString();
    view.showLabel = label_->isChecked() && !view.name.empty();
    const auto typed = ScaleOf(scale_);
    const bool isAutomatic = scale_->currentText() == scale_->itemText(0);
    if (!typed && !isAutomatic) {
        return std::nullopt;
    }
    // The first view leaves room for others beside it.
    view.scale = typed                 ? *typed
                 : sheet.views.empty() ? drawing::SuggestScale(sheet, TheModel(), view, !isPictorial_)
                                       : drawing::MainScale(sheet);
    return view;
}

kernel::Result<bool> BaseViewPanel::Build(Drawing& drawing, bool withNext) {
    using Out = kernel::Result<bool>;
    Sheet& sheet = drawing.sheets[index_];
    const auto view = BaseFor(sheet);
    if (!view) {
        return Out::Failure(ScaleHelp().toStdString());
    }
    if (only_.IsMissing()) {
        return Out::Failure(BodyChoice::Help().toStdString());
    }
    if (workspace_.workspace_.drawingFile_ && !drawing::FindSource(drawing, source_)) {
        drawing.sources.push_back({source_, workspace_.workspace_.drawingFile_->models.at(source_).file.toStdString()});
    }
    const auto& placing = *workspace_.workspace_.drawingCanvas_->CurrentPlacing();
    const auto place = [&](Drawing& on, double size, bool next) {
        View sized = *view;
        sized.scale = size;
        std::vector<int> made{drawing::PlaceView(on, on.sheets[index_], TheModel(), std::move(sized), placing.base)};
        PlaceBeside(on, on.sheets[index_], TheModel(), made.front(), placing, next, made);
        return made;
    };
    const double size = ScaleOf(scale_) ? view->scale : drawing::ScaleWithRoom(view->scale, [&](double smaller) {
        Drawing trial = drawing;
        const auto made = place(trial, smaller, false);
        return drawing::HaveRoom(trial.sheets[index_], TheModel(), made, taken_);
    });
    const auto added = place(drawing, size, withNext);
    if (sizes_->isChecked()) {
        drawing::AutoOptions options;
        options.unit = document::MillimetersIn(workspace_.workspace_.Unit());
        drawing::DimensionViews(drawing, sheet, added, TheModel(), options);
    }
    return Out::Success(true);
}

void BaseViewPanel::Preview() {
    Drawing next = workspace_.workspace_.drawing_.Get();
    const auto built = Build(next, true);
    panel_.SetMessage(built ? QString() : QString::fromStdString(built.error));
    workspace_.workspace_.drawingCanvas_->SetPreview(built ? std::optional(std::move(next)) : std::nullopt);
}

void BaseViewPanel::ConnectFile() {
    if (file_) {
        QObject::connect(file_, &QComboBox::currentIndexChanged, &panel_, [this](int chosen) { Use(chosen); });
        QObject::connect(another_, &QPushButton::clicked, &panel_, [this] { OnAnother(); });
    }
}

void BaseViewPanel::Use(int chosen) {
    const auto id = workspace_.workspace_.DrawnIdOf(file_->itemData(chosen).toString());
    if (!id) {
        const QSignalBlocker quiet(file_); // The one before stays.
        file_->setCurrentIndex(std::max(0, file_->findData(workspace_.workspace_.drawingFile_->models.at(source_).file)));
        return;
    }
    source_ = *id;
    choices_ = workspace_.workspace_.DrawingArrangements(source_);
    {
        const QSignalBlocker quiet(parts_);
        parts_->clear();
        for (const auto& [text, arrangement] : choices_) {
            parts_->addItem(text);
            if (arrangement == workspace_.workspace_.ArrangementToStart(source_)) {
                parts_->setCurrentIndex(parts_->count() - 1);
            }
        }
    }
    ShowParts();
    only_.SetBodies(workspace_.workspace_.DrawnBodies(source_), {});
    ShowAnnotations();
    workspace_.workspace_.ClearError();
    Preview();
}

void BaseViewPanel::OnAnother() {
    const QString found = workspace_.workspace_.AskWhatToDraw();
    if (found.isEmpty()) {
        return;
    }
    if (file_->findData(found) < 0) {
        const QSignalBlocker quiet(file_);
        file_->addItem(QFileInfo(found).completeBaseName(), found);
    }
    file_->setCurrentIndex(file_->findData(found));
}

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
    BaseViewPanel(*this, source, files).Run();
}

/// The panel of a view of a drawing
class ViewEditing {
public:
    ViewEditing(DrawingViewCommands& workspace, int id, const View& old, const drawing::Model& model, bool isDraft,
                bool hasParent, bool isFlat, bool isLettered)
        : workspace_(workspace),
          id_(id),
          old_(old),
          model_(model),
          isDraft_(isDraft),
          hasParent_(hasParent),
          isFlat_(isFlat),
          isLettered_(isLettered) {}

    void Run();

private:
    void BuildPanel();
    void AskSectionAndFence();
    void Change(Drawing& drawing, Sheet& sheet, bool withNext);
    bool IsScaleGood();
    QString Problem();
    void Preview();
    void ConnectInputs();

    DrawingViewCommands& workspace_;
    int id_;
    const View& old_;
    const drawing::Model& model_;
    bool isDraft_;
    bool hasParent_;
    bool isFlat_;
    bool isLettered_;
    ParameterDialog panel_{DrawingViewCommands::tr("Edit View"), &workspace_.workspace_};
    QComboBox* side_ = nullptr;
    QComboBox* parts_ = nullptr;
    int source_ = 0;
    std::vector<std::pair<QString, int>> choices_;
    drawing::Frame frame_;
    bool isPictorial_ = false;
    bool mayFollow_ = false;
    std::optional<BodyChoice> only_;
    QComboBox* scale_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* label_ = nullptr;
    QCheckBox* hidden_ = nullptr;
    QCheckBox* tangent_ = nullptr;
    QCheckBox* threads_ = nullptr;
    QCheckBox* marks_ = nullptr;
    QCheckBox* annotations_ = nullptr;
    QCheckBox* shaded_ = nullptr;
    QCheckBox* bendNotes_ = nullptr;
    QCheckBox* breaks_ = nullptr;
    QCheckBox* crop_ = nullptr;
    QCheckBox* breakOuts_ = nullptr;
    QCheckBox* slices_ = nullptr;
    QCheckBox* overlays_ = nullptr;
    QCheckBox* aligned_ = nullptr;
    QComboBox* method_ = nullptr;
    QListWidget* whole_ = nullptr;
    drawing::DocumentInfo known_;
    QComboBox* fence_ = nullptr;
    kernel::Vec2 center_;
};

void ViewEditing::Run() {
    BuildPanel();
    // A section can leave some of the parts whole.
    AskSectionAndFence();
    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Preview(); });
    ConnectInputs();
    panel_.SetCheck([this]() { return Problem(); });
    Preview(); // Nothing else changes the sheet while the panel is open.
    const bool accepted = panel_.Run();
    Drawing done = workspace_.workspace_.drawing_.Get();
    if (accepted) {
        Change(done, done.sheets[static_cast<std::size_t>(workspace_.workspace_.drawingCanvas_->SheetIndex())], false);
    }
    workspace_.workspace_.drawingCanvas_->StopPlacing();
    if (accepted) {
        workspace_.workspace_.drawingCanvas_->Edit(DrawingViewCommands::tr("Edit View"),
                                                   [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
    }
}

void ViewEditing::BuildPanel() {
    source_ = drawing::SourceOf(workspace_.workspace_.drawingCanvas_->CurrentSheet(), old_);
    choices_ = workspace_.workspace_.DrawingArrangements(source_);
    if (!hasParent_ && !isFlat_ && !isDraft_) {
        parts_ = AddArrangement(panel_, choices_, old_.arrangement);
        panel_.SetShown(parts_, old_.arrangement != 0 || (choices_.size() > 1 && workspace_.workspace_.CountOfBodies(source_) > 1));
        side_ = panel_.AddChoice(QStringLiteral("orientation"), DrawingViewCommands::tr("Orientation:"), SideNames());
        ShowSide(*side_, old_.frame);
    }
    frame_ = old_.frame;
    isPictorial_ = old_.pictorial;
    mayFollow_ = hasParent_ && old_.kind != ViewKind::Detail;
    if (side_) {
        only_.emplace(panel_, workspace_.workspace_.DrawnBodies(source_), old_.bodies);
    }
    scale_ = AddScale(panel_, mayFollow_ ? DrawingViewCommands::tr("As its parent") : QString());
    if (mayFollow_ && old_.scaleOfParent) {
        scale_->setCurrentIndex(0);
    } else {
        scale_->setCurrentText(QString::fromStdString(drawing::ScaleText(old_.scale)));
    }
    name_ = panel_.AddText(QStringLiteral("name"),
                           isLettered_ ? DrawingViewCommands::tr("Letter:") : DrawingViewCommands::tr("Name of the view:"),
                           QString::fromStdString(old_.name));
    label_ = panel_.AddCheck(
        QStringLiteral("label"),
        isLettered_ ? DrawingViewCommands::tr("Letter on the sheet") : DrawingViewCommands::tr("Name on the sheet"),
        old_.showLabel);
    hidden_ = panel_.AddCheck(QStringLiteral("hiddenLines"), DrawingViewCommands::tr("Hidden lines"), old_.hiddenLines);
    tangent_ = panel_.AddCheck(QStringLiteral("tangentEdges"), DrawingViewCommands::tr("Edges between smooth faces"), old_.tangentEdges);
    threads_ = panel_.AddCheck(QStringLiteral("threads"), DrawingViewCommands::tr("Thread lines"), old_.threads);
    marks_ = panel_.AddCheck(QStringLiteral("centerMarks"), DrawingViewCommands::tr("Center marks and center lines"), old_.centerMarks);
    annotations_ = panel_.AddCheck(QStringLiteral("annotations"), DrawingViewCommands::tr("Annotations of the model"), old_.annotations);
    shaded_ = panel_.AddCheck(QStringLiteral("shaded"), DrawingViewCommands::tr("Shaded"), old_.shaded);
    bendNotes_ = panel_.AddCheck(QStringLiteral("bendNotes"), DrawingViewCommands::tr("Angle and radius at each bend"), old_.bendNotes);
    for (auto* ofFolded : {hidden_, tangent_, threads_, annotations_, shaded_}) {
        panel_.SetShown(ofFolded, !isFlat_ && !isDraft_);
    }
    panel_.SetShown(marks_, !isDraft_);
    panel_.SetShown(bendNotes_, isFlat_);
    panel_.SetShown(annotations_, !isFlat_ && !isDraft_ && drawing::ArrangementOf(workspace_.workspace_.drawingCanvas_->CurrentSheet(), old_) == 0);
    const bool hasBreaks = std::any_of(old_.breaks.begin(), old_.breaks.end(), [](const drawing::ViewBreak& part) { return !part.ofParent; });
    breaks_ = hasBreaks ? panel_.AddCheck(QStringLiteral("breaks"),
                                          DrawingViewCommands::tr("Leave out what is between the break lines"), true)
                        : nullptr;
    crop_ = old_.crop ? panel_.AddCheck(QStringLiteral("crop"), DrawingViewCommands::tr("Show only what is inside the frame"), true) : nullptr;
    breakOuts_ = old_.breakOuts.empty() ? nullptr
                                        : panel_.AddCheck(QStringLiteral("breakOuts"),
                                                          DrawingViewCommands::tr("Show the inside at the break-outs"), true);
    slices_ = old_.slices.empty() ? nullptr : panel_.AddCheck(QStringLiteral("slices"), DrawingViewCommands::tr("Show only the slices"), true);
    overlays_ = old_.overlays.empty() ? nullptr
                                      : panel_.AddCheck(QStringLiteral("overlays"),
                                                        DrawingViewCommands::tr("Show the other positions of the parts"), true);
    if (mayFollow_ && !old_.pictorial) {
        aligned_ = panel_.AddCheck(QStringLiteral("aligned"), DrawingViewCommands::tr("In line with its parent"), !old_.isFree);
    }
    auto unfolded = old_;
    unfolded.cutUnfolds = true;
    if (drawing::IsUnfolded(unfolded)) {
        method_ = panel_.AddChoice(QStringLiteral("method"), DrawingViewCommands::tr("Slanted parts of the line:"),
                                   {DrawingViewCommands::tr("Aligned, turned flat in true size"),
                                    DrawingViewCommands::tr("Projected, as seen from the front")});
        method_->setCurrentIndex(old_.cutUnfolds ? 0 : 1);
    }
}

void ViewEditing::AskSectionAndFence() {
    known_ = drawing::InfoOf(workspace_.workspace_.drawingCanvas_->Info(), source_);
    if ((old_.kind == ViewKind::Section || !old_.breakOuts.empty()) && workspace_.workspace_.CountOfBodies(source_) > 1) {
        whole_ = panel_.AddList(QStringLiteral("whole"), DrawingViewCommands::tr("Checked parts are not cut:"), false);
        const std::set<std::string> uncut(old_.whole.begin(), old_.whole.end());
        for (std::size_t i = 0; i < known_.parts.size(); ++i) {
            const auto& part = known_.parts[i];
            if (part.bodies.empty()) {
                continue;
            }
            auto* row = new QListWidgetItem(QString::fromStdString(part.name), whole_);
            row->setData(Qt::UserRole, static_cast<int>(i));
            const auto count = std::count_if(part.bodies.begin(), part.bodies.end(), [&](const std::string& body) { return uncut.contains(body); });
            row->setCheckState(count == static_cast<std::ptrdiff_t>(part.bodies.size()) ? Qt::Checked : count > 0 ? Qt::PartiallyChecked
                                                                                                                  : Qt::Unchecked);
        }
    }
    if (old_.kind == ViewKind::Detail) {
        fence_ = panel_.AddChoice(QStringLiteral("fence"), DrawingViewCommands::tr("Shape:"),
                                  {DrawingViewCommands::tr("Circle"), DrawingViewCommands::tr("Rectangle")});
        fence_->setCurrentIndex(old_.detailHalf ? 1 : 0);
    }
    center_ = drawing::ToSheet(old_, model_.Geometry(workspace_.workspace_.drawingCanvas_->CurrentSheet(), old_)->Center());
}

void ViewEditing::Change(Drawing& drawing, Sheet& sheet, bool withNext) {
    drawing::ChangeInPlace(drawing, sheet, Centers(model_), [&]() {
        View& view = *drawing::FindView(sheet, id_);
        if (side_) {
            view.frame = frame_;
            view.pictorial = isPictorial_;
        }
        if (parts_) {
            view.arrangement = choices_[static_cast<std::size_t>(parts_->currentIndex())].second;
        }
        if (only_ && !only_->IsMissing()) {
            view.bodies = only_->Chosen();
        }
        view.scaleOfParent = mayFollow_ && scale_->currentText() == scale_->itemText(0);
        view.scale = ScaleOf(scale_).value_or(view.scale);
        view.hiddenLines = hidden_->isChecked();
        view.tangentEdges = tangent_->isChecked();
        view.threads = threads_->isChecked();
        if (method_) {
            view.cutUnfolds = method_->currentIndex() == 0;
        }
        if (whole_) {
            std::set<std::string> uncut(old_.whole.begin(), old_.whole.end());
            for (int i = 0; i < whole_->count(); ++i) {
                const auto state = whole_->item(i)->checkState();
                for (const auto& body : known_.parts[static_cast<std::size_t>(whole_->item(i)->data(Qt::UserRole).toInt())].bodies) {
                    if (state == Qt::Checked) {
                        uncut.insert(body);
                    } else if (state == Qt::Unchecked) {
                        uncut.erase(body);
                    }
                }
            }
            view.whole.assign(uncut.begin(), uncut.end());
        }
        view.centerMarks = marks_->isChecked();
        view.annotations = annotations_->isChecked();
        view.shaded = shaded_->isChecked();
        view.bendNotes = bendNotes_->isChecked();
        if (breaks_ && !breaks_->isChecked()) {
            view.breaks.clear();
        }
        if (crop_ && !crop_->isChecked()) {
            view.crop.reset();
        }
        if (breakOuts_ && !breakOuts_->isChecked()) {
            view.breakOuts.clear();
        }
        if (slices_ && !slices_->isChecked()) {
            view.slices.clear();
        }
        if (overlays_ && !overlays_->isChecked()) {
            view.overlays.clear();
        }
        if (aligned_) {
            view.isFree = !aligned_->isChecked();
        }
        if (fence_ && (fence_->currentIndex() == 1) != view.detailHalf.has_value()) {
            view.detailHalf = fence_->currentIndex() == 1 ? std::optional(kernel::Vec2{view.detailRadius, view.detailRadius}) : std::nullopt;
        }
        if (const auto typed = name_->text().trimmed().toStdString(); !typed.empty() || !isLettered_) {
            view.name = typed;
        }
        view.showLabel = label_->isChecked() && (!view.name.empty() || isFlat_);
    });
    if (const auto& placing = workspace_.workspace_.drawingCanvas_->CurrentPlacing()) {
        drawing::MoveView(sheet, id_, {placing->base.u - center_.u, placing->base.v - center_.v});
        std::vector<int> added;
        PlaceBeside(drawing, sheet, model_, id_, *placing, withNext, added);
    }
}

bool ViewEditing::IsScaleGood() {
    return ScaleOf(scale_) || (mayFollow_ && scale_->currentText() == scale_->itemText(0));
}

QString ViewEditing::Problem() {
    return !IsScaleGood() ? ScaleHelp() : only_ && only_->IsMissing() ? BodyChoice::Help()
                                                                      : QString();
}

void ViewEditing::Preview() {
    Drawing next = workspace_.workspace_.drawing_.Get();
    Change(next, next.sheets[static_cast<std::size_t>(workspace_.workspace_.drawingCanvas_->SheetIndex())], true);
    workspace_.workspace_.drawingCanvas_->SetPreview(std::move(next));
    panel_.SetMessage(Problem());
}

void ViewEditing::ConnectInputs() {
    if (side_) {
        panel_.AddNote(QStringLiteral("placingHelp"))->setText(PlacingHelp());
        QObject::connect(side_, &QComboBox::currentIndexChanged, &panel_, [&](int chosen) {
            if (chosen >= 0 && chosen < static_cast<int>(std::size(kSides))) {
                frame_ = drawing::FrameOf(kSides[chosen]);
                isPictorial_ = chosen == kIsometric;
                Preview();
            }
        });
        QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel_, [this]() { Preview(); });
        QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::PlacingChanged, &panel_, [this]() { Preview(); });
        QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::BaseTurned, &panel_,
                         [&](const drawing::Frame& turned, bool pictorial) {
                             frame_ = turned;
                             isPictorial_ = pictorial;
                             ShowSide(*side_, frame_);
                             Preview();
                         });
        QObject::connect(workspace_.workspace_.drawingCanvas_, &DrawingCanvas::PlacingEnded, &panel_,
                         [&](bool isAccepted) { isAccepted ? panel_.accept() : panel_.reject(); });
        workspace_.workspace_.drawingCanvas_->StartPlacing(id_, center_);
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
    ViewEditing(*this, id, old, model, isDraft, hasParent, isFlat, isLettered).Run();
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
