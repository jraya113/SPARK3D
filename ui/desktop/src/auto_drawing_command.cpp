#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_body_choice.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "workspace_commands.hpp"
#include "spark3d/drawing/first_drawing.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QSignalBlocker>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

/// The panel that makes drawings by itself
class AutomaticDrawing {
public:
    AutomaticDrawing(DesktopWorkspace& workspace, int source, std::vector<QString>& files, bool isNewSheet, int before,
                     std::size_t index)
        : workspace_(workspace), source_(source), files_(files), isNewSheet_(isNewSheet), before_(before), index_(index) {}

    void Run();

private:
    void BuildPanel();
    kernel::Result<drawing::FirstDrawing> Build(Drawing& drawing);
    void Preview();

    DesktopWorkspace& workspace_;
    int source_;
    std::vector<QString>& files_;
    bool isNewSheet_;
    int before_;
    std::size_t index_;
    ParameterDialog panel_{DesktopWorkspace::tr("Automatic Drawing"), &workspace_};
    std::optional<BodyChoice> only_;
    QCheckBox* isometric_ = nullptr;
    QCheckBox* hidden_ = nullptr;
    QCheckBox* sizes_ = nullptr;
    QCheckBox* notes_ = nullptr;
    QCheckBox* parts_ = nullptr;
};

void AutomaticDrawing::Run() {
    BuildPanel();

    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Preview(); });
    QObject::connect(workspace_.drawingCanvas_, &DrawingCanvas::ViewFinished, &panel_,
                     [this]() { Preview(); }); // The layout follows from what the views show.
    Preview();
    bool accepted = panel_.Run();
    Drawing done = workspace_.drawing_.Get();
    kernel::Result<drawing::FirstDrawing> made;
    while (accepted) {
        done = workspace_.drawing_.Get();
        const auto& model = workspace_.drawingCanvas_->CurrentModel();
        const int guesses = model.Guesses();
        made = Build(done);
        if (model.IsStopped() || (model.Waiting() == 0 && model.Guesses() == guesses)) { // Only finished views can be measured.
            break;
        }
        accepted = WaitForViews(model, &workspace_);
    }
    workspace_.drawingCanvas_->SetPreview(std::nullopt);
    if (accepted && !made) {
        workspace_.Refuse(QString::fromStdString(made.error));
    }
    if (!accepted || !made) {
        if (isNewSheet_) {
            workspace_.commands_->sheets.OnDeleteSheet();
            workspace_.sheetTabs_->setCurrentIndex(before_);
        }
        return;
    }
    workspace_.drawingCanvas_->Edit(DesktopWorkspace::tr("Automatic Drawing"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
    emit workspace_.StatusMessage(
        DesktopWorkspace::tr("Views made: %1. Check that the sizes say what matters for this part. Drag a view to move it.")
            .arg(made.value.views.size()));
}

void AutomaticDrawing::BuildPanel() {
    if (files_.size() > 1) {
        auto* file = panel_.AddChoice(QStringLiteral("file"), DesktopWorkspace::tr("File:"), {});
        for (const auto& each : files_) {
            file->addItem(QFileInfo(each).completeBaseName(), each);
        }
        QObject::connect(file, &QComboBox::currentIndexChanged, &panel_, [this, file](int chosen) {
            if (const auto id = workspace_.DrawnIdOf(file->itemData(chosen).toString())) {
                source_ = *id;
                only_->SetBodies(workspace_.DrawnBodies(source_), {});
                return;
            }
            const QSignalBlocker quiet(file); // The one before stays.
            file->setCurrentIndex(std::max(0, file->findData(workspace_.drawingFile_->models.at(source_).file)));
        });
    }
    only_.emplace(panel_, workspace_.DrawnBodies(source_), std::vector<std::string>{});
    isometric_ = panel_.AddCheck(QStringLiteral("isometric"), DesktopWorkspace::tr("Isometric view"), true);
    hidden_ = panel_.AddCheck(QStringLiteral("hiddenLines"), DesktopWorkspace::tr("Hidden lines"), true);
    sizes_ = panel_.AddCheck(QStringLiteral("dimensions"), DesktopWorkspace::tr("Dimensions"), true);
    notes_ = panel_.AddCheck(QStringLiteral("holeNotes"), DesktopWorkspace::tr("Notes at holes"), true);
    parts_ = panel_.AddCheck(QStringLiteral("partsList"), DesktopWorkspace::tr("Parts list and balloons"), true);
}

kernel::Result<drawing::FirstDrawing> AutomaticDrawing::Build(Drawing& drawing) {
    if (only_->IsMissing()) {
        return kernel::Result<drawing::FirstDrawing>::Failure(BodyChoice::Help().toStdString());
    }
    if (workspace_.drawingFile_ && !drawing::FindSource(drawing, source_)) {
        drawing.sources.push_back({source_, workspace_.drawingFile_->models.at(source_).file.toStdString()});
    }
    drawing::View base;
    base.arrangement = workspace_.ArrangementToStart(source_);
    base.source = source_;
    base.bodies = only_->Chosen();
    drawing::FirstDrawingOptions options;
    options.isometric = isometric_->isChecked();
    options.hiddenLines = hidden_->isChecked();
    options.sizes = sizes_->isChecked();
    options.holeNotes = notes_->isChecked();
    options.partsList = parts_->isChecked();
    const bool isAssembly = (base.bodies.empty() ? workspace_.CountOfBodies(source_) : base.bodies.size()) > 1;
    panel_.SetShown(parts_, isAssembly);
    panel_.SetShown(notes_, !isAssembly);
    return drawing::MakeFirstDrawing(drawing, index_, workspace_.drawingCanvas_->CurrentModel(), workspace_.drawingCanvas_->Info(), base, options);
}

void AutomaticDrawing::Preview() {
    Drawing next = workspace_.drawing_.Get();
    const auto made = Build(next);
    panel_.SetMessage(
        !made ? QString::fromStdString(made.error)
        : made.value.isCrowded
            ? DesktopWorkspace::tr("It is crowded here. Choose larger paper in Sheet Setup, or move things apart afterwards.")
            : QString());
    workspace_.drawingCanvas_->SetPreview(made ? std::optional(std::move(next)) : std::nullopt);
}

void DesktopWorkspace::OnAutoDrawing() {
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
    const bool isNewSheet = !drawingCanvas_->CurrentSheet().views.empty();
    const int before = drawingCanvas_->SheetIndex();
    if (isNewSheet) {
        commands_->sheets.OnNewSheet();
    }
    const auto index = static_cast<std::size_t>(drawingCanvas_->SheetIndex());
    AutomaticDrawing(*this, source, files, isNewSheet, before, index).Run();
}

} // namespace spark3d::ui::desktop
