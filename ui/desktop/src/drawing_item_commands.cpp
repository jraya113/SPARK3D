// Commands of the Drawing tab that make several things at once, and what the user adds to a sheet by hand
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>

#include <algorithm>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;
using drawing::View;

namespace {

constexpr int kMostRows = 200;
constexpr int kMostColumns = 20;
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

QString CellText(const QTableWidget& table, int row, int column) {
    const auto* item = table.item(row, column);
    return item ? item->text().trimmed() : QString();
}

/// Puts texts into the table from this cell on. The table grows when they need more room.
void Fill(QTableWidget& table, int row, int column, const std::vector<std::vector<std::string>>& rows) {
    std::size_t wide = 0;
    for (const auto& each : rows) {
        wide = std::max(wide, each.size());
    }
    table.setRowCount(std::min(kMostRows, std::max(table.rowCount(), row + static_cast<int>(rows.size()))));
    table.setColumnCount(std::min(kMostColumns, std::max(table.columnCount(), column + static_cast<int>(wide))));
    for (int r = row; r < table.rowCount() && r - row < static_cast<int>(rows.size()); ++r) {
        const auto& texts = rows[static_cast<std::size_t>(r - row)];
        for (int c = column; c < table.columnCount() && c - column < static_cast<int>(texts.size()); ++c) {
            table.setItem(r, c, new QTableWidgetItem(QString::fromStdString(texts[static_cast<std::size_t>(c - column)])));
        }
    }
}

} // namespace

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

// --- Flat patterns ---

void DesktopWorkspace::OnFlatView() {
    if (!RequireBodiesToDraw()) {
        return;
    }
    const auto model = DrawingModel();
    std::vector<drawing::FlatSheet> flats; // Of all files that the drawing shows
    std::vector<int> sources;
    for (const int id : DrawnIds()) {
        const auto& own = model->Flats(id);
        flats.insert(flats.end(), own.begin(), own.end());
        sources.insert(sources.end(), own.size(), id);
    }
    if (flats.empty()) {
        Refuse(tr("The model has no sheet metal part that can be unfolded. Make one in the Sheet Metal tab first."));
        return;
    }
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);

    ParameterDialog panel(tr("Flat Pattern"), this);
    QStringList names;
    int current = 0;
    for (std::size_t i = 0; drawingFile_ && i < flats.size(); ++i) {
        const auto& drawn = drawingFile_->models.at(sources[i]);
        const auto body = std::find_if(drawn.bodies.begin(), drawn.bodies.end(), [&](const auto& each) { return each.id == flats[i].body; });
        names << QFileInfo(drawn.file).completeBaseName() + QStringLiteral(": ") + body->name;
    }
    for (const auto& flat : flats) {
        for (const auto& body : session_.ListBodies()) {
            if (body.id == flat.body) {
                current = !selectedItems_.empty() && selectedItems_.back().bodyId == body.id ? static_cast<int>(names.size()) : current;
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
    const auto index = static_cast<std::size_t>(drawingCanvas_->SheetIndex());
    const auto info = DrawingInfo();
    const auto taken = drawing::TakenAreas(drawing_.Get(), index, *model, info);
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
    if (RunDrawingPanel(panel, tr("Flat Pattern"), change, [&]() { panel.SetMessage(isScaleGood() ? QString() : ScaleHelp()); })) {
        drawingCanvas_->SelectItem(added);
        emit StatusMessage(tr("The flat pattern follows the part. Drag it or its table to move them."));
    }
}

void DesktopWorkspace::OnBendTable() {
    GoToSheet();
    const auto kind = drawing::TableKind::Bends;
    const auto& sheet = drawingCanvas_->CurrentSheet();
    const View* view = nullptr;
    const View* listed = nullptr;
    for (const int id : ViewsToChange()) {
        const auto* each = drawing::FindView(sheet, id);
        if (each->flat.empty()) {
            continue;
        }
        const bool hasTable = std::any_of(sheet.tables.begin(), sheet.tables.end(), [&](const auto& table) { return table.kind == kind && table.view == id; });
        if (hasTable) {
            listed = each;
        } else if (!view) {
            view = each;
        }
    }
    if (!view && listed) {
        const auto table = std::find_if(sheet.tables.begin(), sheet.tables.end(), [&](const auto& each) { return each.kind == kind && each.view == listed->id; });
        drawingCanvas_->SelectItem(table->id);
        emit StatusMessage(tr("This sheet already has this table."));
        return;
    }
    if (!view) {
        Refuse(tr("A bend table belongs to a flat pattern. Add one with Drawing > Flat Pattern first."));
        return;
    }
    if (drawingCanvas_->CurrentModel().Geometry(sheet, *view)->bends.empty()) {
        Refuse(tr("This part has no bends."));
        return;
    }
    int added = 0;
    const int of = view->id;
    drawingCanvas_->Edit(tr("Bend Table"), [&](Drawing& drawing, Sheet& shown) {
        added = drawing::AddTable(drawing, shown, {0, kind, drawing::TablePlace(shown, kind), of, {}, {}});
        drawing::MoveToFreePlace(drawing, static_cast<std::size_t>(drawingCanvas_->SheetIndex()), added, drawingCanvas_->CurrentModel(), DrawingInfo());
    });
    drawingCanvas_->SelectItem(added);
    emit StatusMessage(tr("The list follows the model. Drag it to move it."));
}

// --- Dimensions ---

void DesktopWorkspace::OnAutoDimension() {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto views = ViewsToChange();
    if (views.empty()) {
        Refuse(tr("Add a base view first."));
        return;
    }
    if (!WaitUntilDrawn()) {
        return;
    }
    ParameterDialog panel(tr("Automatic Dimensions"), this);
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
        options.unit = DrawingInfo().unit;
        static constexpr drawing::SetKind kKinds[] = {drawing::SetKind::Baseline, drawing::SetKind::Chain, drawing::SetKind::Ordinate};
        options.places = places->currentIndex() < 3 ? std::optional(kKinds[std::max(0, places->currentIndex())]) : std::nullopt;
        added = drawing::DimensionViews(drawing, sheet, views, drawingCanvas_->CurrentModel(), options);
        panel.SetMessage(added > 0 ? QString() : tr("The views already say all this."));
    };
    if (RunDrawingPanel(panel, tr("Automatic Dimensions"), change)) {
        emit StatusMessage(tr("Added %n dimension(s). Check that they say what matters for this part.", nullptr, added));
    }
}

void DesktopWorkspace::OnArrangeDimensions() {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto& shown = drawingCanvas_->CurrentSheet();
    if (shown.dimensions.empty()) {
        Refuse(tr("This sheet has no dimensions."));
        return;
    }
    if (!WaitUntilDrawn()) {
        return;
    }
    const auto views = ViewsToChange();
    ParameterDialog panel(tr("Arrange Dimensions"), this);
    const bool hasGaps = std::any_of(shown.dimensions.begin(), shown.dimensions.end(), [](const auto& each) { return each.clear; });
    auto* gaps = panel.AddCheck(QStringLiteral("clear"), tr("Gaps where lines cross other dimensions"), hasGaps);
    RunDrawingPanel(panel, tr("Arrange Dimensions"), [&](Drawing& drawing, Sheet& sheet) {
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            drawing::ArrangeDimensions(sheet.dimensions, view, *drawingCanvas_->CurrentModel().Geometry(sheet, view), gaps->isChecked(),
                                       drawing.standard, document::MillimetersIn(Unit()), drawing.styles);
        }
    });
}

// --- Balloons ---

void DesktopWorkspace::OnAutoBalloon() {
    if (!RequireBodiesToDraw()) {
        return;
    }
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto views = ViewsToChange(true);
    if (views.empty()) {
        Refuse(tr("Add a base view first."));
        return;
    }
    if (!WaitUntilDrawn()) {
        return;
    }
    const auto& model = drawingCanvas_->CurrentModel();
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        int added = 0;
        const int first = drawing.nextId;
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            if (!view.flat.empty()) {
                continue;
            }
            const auto geometry = model.Geometry(sheet, view);
            if (const int here = drawing::AddBalloons(drawing, sheet, view, *geometry, drawingCanvas_->Info()); here > 0) {
                for (auto& symbol : sheet.symbols) { // The new ones come last.
                    if (auto* balloon = std::get_if<drawing::Balloon>(&symbol.sign); balloon && symbol.id >= first) {
                        balloon->shape = drawingCanvas_->CurrentBalloonShape();
                    }
                }
                drawing::AlignBalloons(sheet, view, *geometry, drawing::BalloonSide::Around);
                added += here;
            }
        }
        return added;
    };
    Drawing trial = drawing_.Get();
    const int added = change(trial, trial.sheets[static_cast<std::size_t>(drawingCanvas_->SheetIndex())]);
    if (added == 0) {
        emit StatusMessage(tr("Every part that is visible here already has a balloon."));
        return;
    }
    drawingCanvas_->Edit(tr("Automatic Balloons"), [&](Drawing& drawing, Sheet& sheet) { static_cast<void>(change(drawing, sheet)); });
    emit StatusMessage(tr("Added %n balloon(s).", nullptr, added));
}

void DesktopWorkspace::OnAlignBalloons() {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto& shown = drawingCanvas_->CurrentSheet();
    std::vector<int> views;
    for (const int id : ViewsToChange(true)) {
        if (std::any_of(shown.symbols.begin(), shown.symbols.end(),
                        [id](const auto& symbol) { return symbol.view == id && std::holds_alternative<drawing::Balloon>(symbol.sign); })) {
            views.push_back(id);
        }
    }
    if (views.empty()) {
        Refuse(tr("There are no balloons here. Add them with Drawing > Auto Balloon first."));
        return;
    }
    if (!WaitUntilDrawn()) {
        return;
    }
    ParameterDialog panel(tr("Align Balloons"), this);
    auto* side = panel.AddChoice(QStringLiteral("side"), tr("Place:"), {tr("Around the view"), tr("Above"), tr("Below"), tr("At the left"), tr("At the right")});
    auto* numbers = panel.AddChoice(QStringLiteral("numbers"), tr("Numbers:"),
                                    {tr("As they are"), tr("In this order"), tr("In the order of the model")});
    RunDrawingPanel(panel, tr("Align Balloons"), [&](Drawing& drawing, Sheet& sheet) {
        const auto& model = drawingCanvas_->CurrentModel();
        for (const int id : views) {
            const View& view = *drawing::FindView(std::as_const(sheet), id);
            drawing::AlignBalloons(sheet, view, *model.Geometry(sheet, view), static_cast<drawing::BalloonSide>(std::max(0, side->currentIndex())));
        }
        if (numbers->currentIndex() == 1) {
            const View& view = *drawing::FindView(std::as_const(sheet), views.front());
            drawing::NumberByBalloons(drawing, sheet, view, *model.Geometry(sheet, view), drawingCanvas_->Info());
        } else if (numbers->currentIndex() == 2) {
            drawing.partOrder.clear();
        }
    });
}

// --- What the user draws ---

void DesktopWorkspace::EditDrawingSketch(int id) {
    const auto old = *drawing::FindSketch(drawingCanvas_->CurrentSheet(), id);
    const bool isRevision = old.kind == drawing::SketchKind::Cloud || old.kind == drawing::SketchKind::Tag;
    ParameterDialog panel(isRevision ? tr("Edit Revision Mark") : tr("Edit Line"), this);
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
    RunDrawingPanel(panel, isRevision ? tr("Edit Revision Mark") : tr("Edit Line"), [&](Drawing&, Sheet& sheet) {
        auto& sketch = *drawing::FindSketch(sheet, id);
        if (revision) {
            sketch.text = revision->text().trimmed().toStdString();
        } else {
            sketch.style = static_cast<drawing::SketchStyle>(std::max(0, style->currentIndex()));
        }
    });
}

void DesktopWorkspace::OnInsertSheetPicture() {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const QString file = files::OpenFileName(this, tr("Insert Picture"), QString(), tr("Pictures (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"));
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
        Refuse(tr("This picture could not be read."));
        return;
    }
    const auto bytes = std::make_shared<const std::string>(CleanPicture(image));
    const double ratio = static_cast<double>(image.height()) / image.width();
    int added = 0;
    drawingCanvas_->Edit(tr("Insert Picture"), [&](Drawing& drawing, Sheet& sheet) {
        const double width = std::min({100.0, sheet.width / 3.0, sheet.height / 3.0 / ratio});
        const auto middle = drawing::FreeCenter(sheet);
        added = drawing::AddPicture(drawing, sheet, {0, {middle.u - 0.5 * width, middle.v - 0.5 * width * ratio}, width, width * ratio, bytes});
    });
    drawingCanvas_->SelectItem(added);
    emit StatusMessage(tr("Drag the picture to move it. Double-click it to change its size."));
}

void DesktopWorkspace::EditDrawingPicture(int id) {
    const auto old = *drawing::FindPicture(drawingCanvas_->CurrentSheet(), id);
    ParameterDialog panel(tr("Edit Picture"), this);
    auto* width = panel.AddLength(QStringLiteral("width"), tr("Width:"), old.width, 1.0, 5000.0);
    RunDrawingPanel(panel, tr("Edit Picture"), [&](Drawing&, Sheet& sheet) {
        auto& picture = *drawing::FindPicture(sheet, id);
        picture.width = width->value();
        picture.height = old.height * width->value() / old.width;
        // The upper left corner stays.
        picture.at.v = old.at.v + old.height - picture.height;
    });
}

void DesktopWorkspace::EditCustomTable(int id) {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    ParameterDialog panel(id == 0 ? tr("Custom Table") : tr("Edit Table"), this);
    auto* table = new QTableWidget(4, 3, &panel);
    table->setObjectName(QStringLiteral("cells"));
    table->setMinimumSize(250, 220);
    table->horizontalHeader()->setDefaultSectionSize(90);
    table->horizontalHeader()->hide();
    table->setToolTip(tr("The first row holds the headings. Ctrl+V pastes cells from a spreadsheet"));
    panel.AddWidget(table);
    if (id == 0) {
        Fill(*table, 0, 0, {{tr("Item").toStdString(), tr("Description").toStdString(), tr("Value").toStdString()}});
    } else {
        const auto& cells = drawing::FindTable(drawingCanvas_->CurrentSheet(), id)->cells;
        table->setRowCount(static_cast<int>(cells.size()));
        table->setColumnCount(static_cast<int>(cells.front().size()));
        Fill(*table, 0, 0, cells);
    }
    const auto here = [table](bool row) { return row ? std::max(0, table->currentRow()) : std::max(0, table->currentColumn()); };
    auto* buttons = new QWidget(&panel);
    auto* grid = new QGridLayout(buttons);
    grid->setContentsMargins(0, 0, 0, 0);
    panel.AddWidget(buttons);
    const auto button = [&](const char* name, const QString& text, auto run) {
        auto* made = new QPushButton(text, buttons);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        const int count = grid->count();
        grid->addWidget(made, count / 2, count % 2);
        connect(made, &QPushButton::clicked, &panel, [&panel, table, run]() {
            {
                const QSignalBlocker quiet(table);
                run();
            }
            table->viewport()->update();
            emit panel.ValueChanged();
        });
    };
    button("addRow", tr("Add Row"), [table, here]() {
        if (table->rowCount() < kMostRows) {
            table->insertRow(table->currentRow() < 0 ? table->rowCount() : here(true) + 1);
        }
    });
    button("addColumn", tr("Add Column"), [table, here]() {
        if (table->columnCount() < kMostColumns) {
            table->insertColumn(table->currentColumn() < 0 ? table->columnCount() : here(false) + 1);
        }
    });
    button("removeRow", tr("Remove Row"), [table, here]() {
        if (table->rowCount() > 1) {
            table->removeRow(table->currentRow() < 0 ? table->rowCount() - 1 : here(true));
        }
    });
    button("removeColumn", tr("Remove Column"), [table, here]() {
        if (table->columnCount() > 1) {
            table->removeColumn(table->currentColumn() < 0 ? table->columnCount() - 1 : here(false));
        }
    });
    button("readTable", tr("Read CSV File..."), [this, &panel, table]() {
        const QString file = files::OpenFileName(this, tr("Read Table"), QString(), tr("Tables (*.csv *.txt)"));
        picked::File source(file);
        if (file.isEmpty() || !source.open(QIODevice::ReadOnly)) {
            return;
        }
        const auto read = document::ReadCsv(source.read(1'000'000).toStdString());
        if (!read || read.value.rows.empty()) {
            panel.SetMessage(read ? tr("The file is empty.") : QString::fromStdString(read.error));
            return;
        }
        table->clear();
        table->setRowCount(1);
        table->setColumnCount(1);
        Fill(*table, 0, 0, read.value.rows);
    });
    auto* paste = new QShortcut(QKeySequence::Paste, table);
    paste->setContext(Qt::WidgetShortcut);
    connect(paste, &QShortcut::activated, &panel, [&panel, table, here]() {
        std::vector<std::vector<std::string>> rows;
        for (const auto& line : QApplication::clipboard()->text().remove(QLatin1Char('\r')).split(QLatin1Char('\n'))) {
            auto& row = rows.emplace_back();
            for (const auto& cell : line.split(QLatin1Char('\t'))) {
                row.push_back(cell.toStdString());
            }
        }
        if (rows.size() > 1 && rows.back() == std::vector<std::string>{""}) {
            rows.pop_back(); // A spreadsheet ends its last row too.
        }
        {
            const QSignalBlocker quiet(table);
            Fill(*table, here(true), here(false), rows);
        }
        table->viewport()->update();
        emit panel.ValueChanged();
    });
    connect(table, &QTableWidget::cellChanged, &panel, [&panel]() { emit panel.ValueChanged(); });

    int shown = id;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        std::vector<std::vector<std::string>> cells;
        for (int row = 0; row < table->rowCount(); ++row) {
            auto& texts = cells.emplace_back();
            for (int column = 0; column < table->columnCount(); ++column) {
                texts.push_back(CellText(*table, row, column).toStdString());
            }
        }
        if (id == 0) {
            const auto kind = drawing::TableKind::Custom;
            drawing::Table made{0, kind, drawing::TablePlace(sheet, kind), 0, {}, {}};
            made.cells = std::move(cells);
            shown = drawing::AddTable(drawing, sheet, std::move(made));
        } else {
            drawing::FindTable(sheet, id)->cells = std::move(cells);
        }
    };
    if (RunDrawingPanel(panel, id == 0 ? tr("Custom Table") : tr("Edit Table"), change)) {
        drawingCanvas_->SelectItem(shown);
    }
}

} // namespace spark3d::ui::desktop
