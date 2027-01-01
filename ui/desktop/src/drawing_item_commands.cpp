// Commands of the Drawing tab that make several things at once, and what the user adds to a sheet by hand
#include "drawing_item_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>

#include <algorithm>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::View;

namespace {

constexpr int kMostPixels = 2000; // Along the longer side of a picture. Enough for 170 mm at 300 dpi

/// The picture as a new file, without the date, the place and the names that a camera or a program wrote into the old one.
std::string CleanPicture(const QImage& image) {
    const QImage small = std::max(image.width(), image.height()) > kMostPixels
                             ? image.scaled(kMostPixels, kMostPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                             : image;
    QImage clean(small.size(), small.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    clean.fill(small.hasAlphaChannel() ? Qt::transparent : Qt::white);
    {
        QPainter painter(&clean);
        painter.drawImage(QRect(QPoint(), small.size()), small);
    }
    const auto save = [&clean](const char* format, int quality) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        clean.save(&buffer, format, quality);
        return bytes;
    };
    QByteArray best = save("PNG", -1);
    if (!clean.hasAlphaChannel() && best.size() > 300'000) { // A photo. A line drawing stays sharp as PNG.
        if (QByteArray photo = save("JPG", 90); !photo.isEmpty() && photo.size() < best.size()) {
            best = std::move(photo);
        }
    }
    return best.toBase64().toStdString();
}

} // namespace

// --- Dimensions ---

void DrawingItemCommands::OnAutoDimension() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto views = workspace_.ViewsToChange();
    if (views.empty()) {
        workspace_.Refuse(tr("Add a base view first."));
        return;
    }
    if (!workspace_.WaitUntilDrawn()) {
        return;
    }
    ParameterDialog panel(tr("Automatic Dimensions"), &workspace_);
    auto* overall = panel.AddCheck(QStringLiteral("overall"), tr("Overall size"), true);
    auto* holes = panel.AddCheck(QStringLiteral("holes"), tr("Holes and circles"), true);
    auto* radii = panel.AddCheck(QStringLiteral("radii"), tr("Radii"), true);
    auto* places = panel.AddChoice(QStringLiteral("places"), tr("Places of holes and steps:"),
                                   {tr("From one edge"), tr("From one to the next"), tr("Only numbers"), tr("None")});
    int added = 0;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        drawing::AutoOptions options;
        options.overall = overall->isChecked();
        options.holes = holes->isChecked();
        options.radii = radii->isChecked();
        options.unit = workspace_.DrawingInfo().unit;
        static constexpr drawing::SetKind kKinds[] = {drawing::SetKind::Baseline, drawing::SetKind::Chain, drawing::SetKind::Ordinate};
        options.places = places->currentIndex() < 3 ? std::optional(kKinds[std::max(0, places->currentIndex())]) : std::nullopt;
        added = drawing::DimensionViews(drawing, sheet, views, workspace_.drawingCanvas_->CurrentModel(), options);
        panel.SetMessage(added > 0 ? QString() : tr("The views already say all this."));
    };
    if (workspace_.RunDrawingPanel(panel, tr("Automatic Dimensions"), change)) {
        emit workspace_.StatusMessage(tr("Added %n dimension(s). Check that they say what matters for this part.", nullptr, added));
    }
}

void DrawingItemCommands::OnArrangeDimensions() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto& shown = workspace_.drawingCanvas_->CurrentSheet();
    if (shown.dimensions.empty()) {
        workspace_.Refuse(tr("This sheet has no dimensions."));
        return;
    }
    if (!workspace_.WaitUntilDrawn()) {
        return;
    }
    const auto views = workspace_.ViewsToChange();
    ParameterDialog panel(tr("Arrange Dimensions"), &workspace_);
    const bool hasGaps = std::any_of(shown.dimensions.begin(), shown.dimensions.end(), [](const auto& each) { return each.clear; });
    auto* gaps = panel.AddCheck(QStringLiteral("clear"), tr("Gaps where lines cross other dimensions"), hasGaps);
    workspace_.RunDrawingPanel(panel, tr("Arrange Dimensions"), [&](Drawing& drawing, Sheet& sheet) {
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            drawing::ArrangeDimensions(sheet.dimensions, view, *workspace_.drawingCanvas_->CurrentModel().Geometry(sheet, view), gaps->isChecked(),
                                       drawing.standard, document::MillimetersIn(workspace_.Unit()), drawing.styles);
        }
    });
}

// --- Balloons ---

void DrawingItemCommands::OnAutoBalloon() {
    if (!workspace_.RequireBodiesToDraw()) {
        return;
    }
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto views = workspace_.ViewsToChange(true);
    if (views.empty()) {
        workspace_.Refuse(tr("Add a base view first."));
        return;
    }
    if (!workspace_.WaitUntilDrawn()) {
        return;
    }
    const auto& model = workspace_.drawingCanvas_->CurrentModel();
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        int added = 0;
        const int first = drawing.nextId;
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            if (!view.flat.empty()) {
                continue;
            }
            const auto geometry = model.Geometry(sheet, view);
            if (const int here = drawing::AddBalloons(drawing, sheet, view, *geometry, workspace_.drawingCanvas_->Info()); here > 0) {
                for (auto& symbol : sheet.symbols) { // The new ones come last.
                    if (auto* balloon = std::get_if<drawing::Balloon>(&symbol.sign); balloon && symbol.id >= first) {
                        balloon->shape = workspace_.drawingCanvas_->CurrentBalloonShape();
                    }
                }
                drawing::AlignBalloons(sheet, view, *geometry, drawing::BalloonSide::Around);
                added += here;
            }
        }
        return added;
    };
    Drawing trial = workspace_.drawing_.Get();
    const int added = change(trial, trial.sheets[static_cast<std::size_t>(workspace_.drawingCanvas_->SheetIndex())]);
    if (added == 0) {
        emit workspace_.StatusMessage(tr("Every part that is visible here already has a balloon."));
        return;
    }
    workspace_.drawingCanvas_->Edit(tr("Automatic Balloons"), [&](Drawing& drawing, Sheet& sheet) { static_cast<void>(change(drawing, sheet)); });
    emit workspace_.StatusMessage(tr("Added %n balloon(s).", nullptr, added));
}

void DrawingItemCommands::OnAlignBalloons() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto& shown = workspace_.drawingCanvas_->CurrentSheet();
    std::vector<int> views;
    for (const int id : workspace_.ViewsToChange(true)) {
        if (std::any_of(shown.symbols.begin(), shown.symbols.end(),
                        [id](const auto& symbol) { return symbol.view == id && std::holds_alternative<drawing::Balloon>(symbol.sign); })) {
            views.push_back(id);
        }
    }
    if (views.empty()) {
        workspace_.Refuse(tr("There are no balloons here. Add them with Drawing > Auto Balloon first."));
        return;
    }
    if (!workspace_.WaitUntilDrawn()) {
        return;
    }
    ParameterDialog panel(tr("Align Balloons"), &workspace_);
    auto* side = panel.AddChoice(QStringLiteral("side"), tr("Place:"), {tr("Around the view"), tr("Above"), tr("Below"), tr("At the left"), tr("At the right")});
    auto* numbers = panel.AddChoice(QStringLiteral("numbers"), tr("Numbers:"),
                                    {tr("As they are"), tr("In this order"), tr("In the order of the model")});
    workspace_.RunDrawingPanel(panel, tr("Align Balloons"), [&](Drawing& drawing, Sheet& sheet) {
        const auto& model = workspace_.drawingCanvas_->CurrentModel();
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            drawing::AlignBalloons(sheet, view, *model.Geometry(sheet, view), static_cast<drawing::BalloonSide>(std::max(0, side->currentIndex())));
        }
        if (numbers->currentIndex() == 1) {
            const View& view = *drawing::FindView(std::as_const(sheet), views.front());
            drawing::NumberByBalloons(drawing, sheet, view, *model.Geometry(sheet, view), workspace_.drawingCanvas_->Info());
        } else if (numbers->currentIndex() == 2) {
            drawing.partOrder.clear();
        }
    });
}

// --- What the user draws ---

void DrawingItemCommands::EditDrawingSketch(int id) {
    const auto old = *drawing::FindSketch(workspace_.drawingCanvas_->CurrentSheet(), id);
    const bool isRevision = old.kind == drawing::SketchKind::Cloud || old.kind == drawing::SketchKind::Tag;
    ParameterDialog panel(isRevision ? tr("Edit Revision Mark") : tr("Edit Line"), &workspace_);
    QLineEdit* revision = nullptr;
    QComboBox* style = nullptr;
    if (isRevision) {
        revision = panel.AddText(QStringLiteral("revision"), tr("Revision:"), QString::fromStdString(old.text));
    } else {
        style = panel.AddChoice(QStringLiteral("style"), tr("Line:"), {tr("Thin"), tr("Thick"), tr("Dashed"), tr("Center line")});
        style->setCurrentIndex(static_cast<int>(old.style));
    }
    panel.SetCheck([&]() {
        return old.kind == drawing::SketchKind::Tag && revision->text().trimmed().isEmpty() ? tr("Write the revision first.") : QString();
    });
    workspace_.RunDrawingPanel(panel, isRevision ? tr("Edit Revision Mark") : tr("Edit Line"), [&](Drawing&, Sheet& sheet) {
        auto& sketch = *drawing::FindSketch(sheet, id);
        if (revision) {
            sketch.text = revision->text().trimmed().toStdString();
        } else {
            sketch.style = static_cast<drawing::SketchStyle>(std::max(0, style->currentIndex()));
        }
    });
}

void DrawingItemCommands::OnInsertSheetPicture() {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const QString file = files::OpenFileName(&workspace_, tr("Insert Picture"), QString(), tr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"));
    if (file.isEmpty()) {
        return;
    }
    picked::File source(file);
    QImage image;
    if (source.open(QIODevice::ReadOnly)) {
        QImageReader reader(&source);
        reader.setAutoTransform(true); // A camera says which side is up.
        image = reader.read();
    }
    if (image.isNull()) {
        workspace_.Refuse(tr("This picture could not be read."));
        return;
    }
    const auto bytes = std::make_shared<const std::string>(CleanPicture(image));
    const double ratio = static_cast<double>(image.height()) / image.width();
    int added = 0;
    workspace_.drawingCanvas_->Edit(tr("Insert Picture"), [&](Drawing& drawing, Sheet& sheet) {
        const double width = std::min({100.0, sheet.width / 3.0, sheet.height / 3.0 / ratio});
        const auto middle = drawing::FreeCenter(sheet);
        added = drawing::AddPicture(drawing, sheet, {0, {middle.u - 0.5 * width, middle.v - 0.5 * width * ratio}, width, width * ratio, bytes});
    });
    workspace_.drawingCanvas_->SelectItem(added);
    emit workspace_.StatusMessage(tr("Drag the picture to move it. Double-click it to change its size."));
}

void DrawingItemCommands::EditDrawingPicture(int id) {
    const auto old = *drawing::FindPicture(workspace_.drawingCanvas_->CurrentSheet(), id);
    ParameterDialog panel(tr("Edit Picture"), &workspace_);
    auto* width = panel.AddLength(QStringLiteral("width"), tr("Width:"), old.width, 1.0, 5000.0);
    workspace_.RunDrawingPanel(panel, tr("Edit Picture"), [&](Drawing&, Sheet& sheet) {
        auto& picture = *drawing::FindPicture(sheet, id);
        picture.width = width->value();
        picture.height = old.height * width->value() / old.width;
        // The upper left corner stays.
        picture.at.v = old.at.v + old.height - picture.height;
    });
}

} // namespace spark3d::ui::desktop
