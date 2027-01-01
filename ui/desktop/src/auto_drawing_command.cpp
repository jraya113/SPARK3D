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

    ParameterDialog panel(tr("Automatic Drawing"), this);
    std::optional<BodyChoice> only;
    if (files.size() > 1) {
        auto* file = panel.AddChoice(QStringLiteral("file"), tr("File:"), {});
        for (const auto& each : files) {
            file->addItem(QFileInfo(each).completeBaseName(), each);
        }
        connect(file, &QComboBox::currentIndexChanged, &panel, [this, file, &source, &only](int chosen) {
            if (const auto id = DrawnIdOf(file->itemData(chosen).toString())) {
                source = *id;
                only->SetBodies(DrawnBodies(source), {});
                return;
            }
            const QSignalBlocker quiet(file); // The one before stays.
            file->setCurrentIndex(std::max(0, file->findData(drawingFile_->models.at(source).file)));
        });
    }
    only.emplace(panel, DrawnBodies(source), std::vector<std::string>{});
    auto* isometric = panel.AddCheck(QStringLiteral("isometric"), tr("Isometric view"), true);
    auto* hidden = panel.AddCheck(QStringLiteral("hiddenLines"), tr("Hidden lines"), true);
    auto* sizes = panel.AddCheck(QStringLiteral("dimensions"), tr("Dimensions"), true);
    auto* notes = panel.AddCheck(QStringLiteral("holeNotes"), tr("Notes at holes"), true);
    auto* parts = panel.AddCheck(QStringLiteral("partsList"), tr("Parts list and balloons"), true);

    const auto build = [&](Drawing& drawing) {
        if (only->IsMissing()) {
            return kernel::Result<drawing::FirstDrawing>::Failure(BodyChoice::Help().toStdString());
        }
        if (drawingFile_ && !drawing::FindSource(drawing, source)) {
            drawing.sources.push_back({source, drawingFile_->models.at(source).file.toStdString()});
        }
        drawing::View base;
        base.arrangement = ArrangementToStart(source);
        base.source = source;
        base.bodies = only->Chosen();
        drawing::FirstDrawingOptions options;
        options.isometric = isometric->isChecked();
        options.hiddenLines = hidden->isChecked();
        options.sizes = sizes->isChecked();
        options.holeNotes = notes->isChecked();
        options.partsList = parts->isChecked();
        const bool isAssembly = (base.bodies.empty() ? CountOfBodies(source) : base.bodies.size()) > 1;
        panel.SetShown(parts, isAssembly);
        panel.SetShown(notes, !isAssembly);
        return drawing::MakeFirstDrawing(drawing, index, drawingCanvas_->CurrentModel(), drawingCanvas_->Info(), base, options);
    };
    const auto preview = [&]() {
        Drawing next = drawing_.Get();
        const auto made = build(next);
        panel.SetMessage(!made                    ? QString::fromStdString(made.error)
                         : made.value.isCrowded ? tr("It is crowded here. Choose larger paper in Sheet Setup, or move things apart afterwards.")
                                                : QString());
        drawingCanvas_->SetPreview(made ? std::optional(std::move(next)) : std::nullopt);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, preview);
    connect(drawingCanvas_, &DrawingCanvas::ViewFinished, &panel, preview); // The layout follows from what the views show.
    preview();
    bool accepted = panel.Run();
    Drawing done = drawing_.Get();
    kernel::Result<drawing::FirstDrawing> made;
    while (accepted) {
        done = drawing_.Get();
        const auto& model = drawingCanvas_->CurrentModel();
        const int guesses = model.Guesses();
        made = build(done);
        if (model.IsStopped() || (model.Waiting() == 0 && model.Guesses() == guesses)) { // Only finished views can be measured.
            break;
        }
        accepted = WaitForViews(model, this);
    }
    drawingCanvas_->SetPreview(std::nullopt);
    if (accepted && !made) {
        Refuse(QString::fromStdString(made.error));
    }
    if (!accepted || !made) {
        if (isNewSheet) {
            commands_->sheets.OnDeleteSheet();
            sheetTabs_->setCurrentIndex(before);
        }
        return;
    }
    drawingCanvas_->Edit(tr("Automatic Drawing"), [&](Drawing& drawing, Sheet&) { drawing = std::move(done); });
    emit StatusMessage(tr("Views made: %1. Check that the sizes say what matters for this part. Drag a view to move it.").arg(made.value.views.size()));
}

} // namespace spark3d::ui::desktop
