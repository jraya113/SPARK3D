// Composite parts: the layers on a mold, and their flat patterns.
#include "feature_form.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "spark3d/document/layup.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <limits>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::Layup;
using document::LayupPly;
using document::PlyPiece;
namespace param = document::param;

namespace {

constexpr char kUsualMaterial[] = "Carbon Fiber/Epoxy, Woven";
constexpr QSize kPicture{420, 260};

/// A layer as the panel holds it, with the ID of its sketch.
struct Row {
    LayupPly ply;
    std::string sketch;
};

QString AngleText(double degrees) {
    return QString::number(document::FiberAngle(degrees), 'g', 6) + QChar(0xb0);
}

QTableWidgetItem* Cell(const QString& text, bool isNumber) {
    auto* cell = new QTableWidgetItem(text);
    cell->setToolTip(text);
    if (isNumber) {
        cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return cell;
}

struct Extent {
    kernel::Vec2 min{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    kernel::Vec2 max{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
};
Extent ExtentOf(const kernel::PlyPattern& pattern) {
    Extent e;
    for (const auto& line : pattern.outline) {
        for (const auto& p : line) {
            e.min = {std::min(e.min.u, p.u), std::min(e.min.v, p.v)};
            e.max = {std::max(e.max.u, p.u), std::max(e.max.v, p.v)};
        }
    }
    return e;
}

/// A number made of straight lines, because every cutter can draw those.
void DrawNumber(int number, kernel::Vec2 at, double height, std::vector<io::Polyline2D>& lines) {
    // The strokes of each digit: top, upper right, lower right, bottom, lower left, upper left, middle
    constexpr std::array<int, 10> kStrokes{0b0111111, 0b0000110, 0b1011011, 0b1001111, 0b1100110,
                                           0b1101101, 0b1111101, 0b0000111, 0b1111111, 0b1101111};
    constexpr std::array<std::array<double, 4>, 7> kEnds{{{0, 2, 1, 2}, {1, 2, 1, 1}, {1, 1, 1, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}, {0, 1, 0, 2}, {0, 1, 1, 1}}};
    const double unit = 0.5 * height;
    for (const char digit : std::to_string(number)) {
        for (std::size_t i = 0; i < kEnds.size(); ++i) {
            if ((kStrokes.at(static_cast<std::size_t>(digit - '0')) >> i) & 1) {
                const auto& e = kEnds[i];
                lines.push_back({{{at.u + e[0] * unit, at.v + e[1] * unit}, {at.u + e[2] * unit, at.v + e[3] * unit}}, false});
            }
        }
        at.u += 1.6 * unit;
    }
}

/// The patterns side by side. Outlines are to cut. The number of the layer and an arrow along the fibers are to draw.
io::Drawing2D PatternDrawing(const std::vector<const PlyPiece*>& pieces) {
    io::Drawing2D drawing;
    double left = 0.0;
    for (const auto* piece : pieces) {
        for (const auto& pattern : piece->patterns) {
            const auto extent = ExtentOf(pattern);
            const double width = extent.max.u - extent.min.u;
            const double height = extent.max.v - extent.min.v;
            const kernel::Vec2 by{left - extent.min.u, -extent.min.v};
            for (const auto& line : pattern.outline) {
                io::Polyline2D moved;
                for (const auto& p : line) {
                    moved.points.push_back({p.u + by.u, p.v + by.v});
                }
                drawing.visibleSharp.push_back(std::move(moved));
            }
            const double size = 0.1 * std::min(width, height);
            const kernel::Vec2 middle{by.u, by.v}; // Patterns lie around the middle of their first face.
            drawing.visibleSmooth.push_back({{{middle.u - 2 * size, middle.v}, {middle.u + 2 * size, middle.v}}, false});
            drawing.visibleSmooth.push_back(
                {{{middle.u + 1.4 * size, middle.v + 0.4 * size}, {middle.u + 2 * size, middle.v}, {middle.u + 1.4 * size, middle.v - 0.4 * size}}, false});
            DrawNumber(piece->number, {middle.u - 2 * size, middle.v + 0.4 * size}, size, drawing.visibleSmooth);
            left += width + std::max(10.0, 0.05 * width);
        }
    }
    return drawing;
}

QPixmap PatternPicture(const PlyPiece& piece, const QPalette& colors, double ratio) {
    QPixmap picture(kPicture * ratio);
    picture.setDevicePixelRatio(ratio);
    picture.fill(colors.color(QPalette::Base));
    const auto drawing = PatternDrawing({&piece});
    QRectF bounds;
    for (const auto& line : drawing.visibleSharp) {
        for (const auto& p : line.points) {
            bounds = bounds.isNull() ? QRectF(p.u, p.v, 1.0e-6, 1.0e-6) : bounds.united(QRectF(p.u, p.v, 1.0e-6, 1.0e-6));
        }
    }
    if (bounds.isNull()) {
        return picture;
    }
    constexpr double kBorder = 14.0;
    const double scale = std::min((kPicture.width() - 2 * kBorder) / bounds.width(), (kPicture.height() - 2 * kBorder) / bounds.height());
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto draw = [&](const std::vector<io::Polyline2D>& lines, const QPen& pen) {
        painter.setPen(pen);
        for (const auto& line : lines) {
            QPolygonF points;
            for (const auto& p : line.points) {
                points << QPointF(0.5 * kPicture.width() + (p.u - bounds.center().x()) * scale,
                                  0.5 * kPicture.height() - (p.v - bounds.center().y()) * scale);
            }
            painter.drawPolyline(points);
        }
    };
    draw(drawing.visibleSharp, QPen(colors.color(QPalette::Text), 1.6));
    draw(drawing.visibleSmooth, QPen(colors.color(QPalette::Highlight), 1.6));
    return picture;
}

double LargestStretch(const PlyPiece& piece) {
    double stretch = 0.0;
    for (const auto& pattern : piece.patterns) {
        stretch = std::max(stretch, pattern.flat.largestStretch);
    }
    return stretch;
}

} // namespace

void FeatureForm::CompositeLayup() {
    TargetFaces(Tr("Faces:"), Tr("Select the faces that the layers lie on"));
    Check(param::kFlipped, "flipped", Tr("To the other side"));
    Choice(param::kAxis, "axis", Tr("0 degrees along:"), {Tr("X axis"), Tr("Y axis"), Tr("Z axis")}, 0);

    const auto rows = std::make_shared<std::vector<Row>>();
    if (start_.layup) {
        for (const auto& ply : start_.layup->plies) {
            const auto at = static_cast<std::size_t>(ply.boundary);
            rows->push_back({ply, ply.boundary >= 0 && at < start_.referenceFeatureIds.size() ? start_.referenceFeatureIds[at] : std::string()});
        }
    }
    if (rows->empty()) {
        rows->push_back({{kUsualMaterial, 0.25, 0.0, -1}, {}});
    }
    auto* table = new QTableWidget(0, 4, &panel_);
    table->setObjectName(QStringLiteral("plies"));
    table->setHorizontalHeaderLabels({Tr("Material"), viewport::LengthText(0.0, panel_.Unit()).section(QLatin1Char(' '), -1), Tr("Angle"), Tr("Outline")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMinimumHeight(150);
    table->setWordWrap(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    panel_.AddWidget(table);

    auto* bar = new QWidget(&panel_);
    auto* line = new QHBoxLayout(bar);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(3);
    const auto tool = [&](const char* name, const QString& text, const QString& tip) {
        auto* button = new QToolButton(bar);
        button->setObjectName(QString::fromLatin1(name));
        button->setText(text);
        button->setToolTip(tip);
        line->addWidget(button);
        return button;
    };
    auto* add = tool("addPly", Tr("Add"), Tr("Adds a layer on top of the selected one"));
    auto* remove = tool("removePly", Tr("Remove"), Tr("Removes the selected layer"));
    auto* up = tool("plyUp", Tr("Up"), Tr("Moves the layer towards the mold"));
    auto* down = tool("plyDown", Tr("Down"), Tr("Moves the layer away from the mold"));
    auto* mirror = tool("mirrorPlies", Tr("Mirror"), Tr("Adds the same layers in the opposite order"));
    line->addStretch(1);
    panel_.AddWidget(bar);

    auto* material = panel_.AddChoice(QStringLiteral("plyMaterial"), Tr("Material:"), {});
    for (const auto& known : materials::Library()) {
        if (known.category == "Composite") {
            material->addItem(QString::fromStdString(known.name));
        }
    }
    for (const auto& row : *rows) { // Such as a material of the user
        if (const auto name = QString::fromStdString(row.ply.material); material->findText(name) < 0) {
            material->addItem(name);
        }
    }
    auto* thickness = panel_.AddLength(QStringLiteral("plyThickness"), Tr("Thickness:"), 0.25, 0.001, 100.0);
    auto* angle = panel_.AddAngle(QStringLiteral("plyAngle"), Tr("Fiber angle:"), 0.0, -180.0, 180.0);
    auto* outline = panel_.AddChoice(QStringLiteral("plyOutline"), Tr("Outline:"), {Tr("All of the faces")});
    outline->setItemData(0, QString());
    workspace_.AddReferences(outline, FeatureType::Sketch);
    auto* note = panel_.AddNote(QStringLiteral("facts"));

    const auto list = [=, this](int selected) {
        const QSignalBlocker quiet(table);
        table->setRowCount(static_cast<int>(rows->size()));
        for (int i = 0; i < table->rowCount(); ++i) {
            const auto& row = (*rows)[static_cast<std::size_t>(i)];
            const auto where = outline->findData(QString::fromStdString(row.sketch));
            table->setItem(i, 0, Cell(QString::fromStdString(row.ply.material), false));
            table->setItem(i, 1, Cell(viewport::LengthText(row.ply.thickness, panel_.Unit()).section(QLatin1Char(' '), 0, 0), true));
            table->setItem(i, 2, Cell(AngleText(row.ply.angle), true));
            table->setItem(i, 3, Cell(row.sketch.empty() ? Tr("All") : where < 0 ? Tr("Missing") : outline->itemText(where), false));
        }
        table->setCurrentCell(std::clamp(selected, 0, table->rowCount() - 1), 0);
    };
    const auto show = [=]() { // The selected layer in the fields below
        const auto at = static_cast<std::size_t>(std::max(0, table->currentRow()));
        const Row& row = (*rows)[at];
        const QSignalBlocker one(material), two(thickness), three(angle), four(outline);
        material->setCurrentIndex(material->findText(QString::fromStdString(row.ply.material)));
        thickness->setValue(row.ply.thickness);
        angle->setValue(row.ply.angle);
        outline->setCurrentIndex(outline->findData(QString::fromStdString(row.sketch)));
        remove->setEnabled(rows->size() > 1);
        up->setEnabled(at > 0);
        down->setEnabled(at + 1 < rows->size());
        add->setEnabled(rows->size() < document::kMostPlies);
        mirror->setEnabled(2 * rows->size() <= document::kMostPlies);
    };
    const auto update = [=, this](int selected) {
        list(selected);
        show();
        Changed();
    };
    const auto edited = [=]() {
        Row& row = (*rows)[static_cast<std::size_t>(std::max(0, table->currentRow()))];
        const Row before = row;
        row.ply.material = material->currentText().toStdString();
        row.ply.thickness = thickness->value();
        row.ply.angle = angle->value();
        if (outline->currentIndex() >= 0) {
            row.sketch = outline->currentData().toString().toStdString();
        }
        if (row.ply != before.ply || row.sketch != before.sketch) {
            update(table->currentRow());
        }
    };
    connect(table, &QTableWidget::currentCellChanged, this, [show](int row) {
        if (row >= 0) {
            show();
        }
    });
    connect(material, &QComboBox::currentIndexChanged, this, edited);
    connect(outline, &QComboBox::currentIndexChanged, this, edited);
    connect(thickness, &QDoubleSpinBox::valueChanged, this, edited);
    connect(angle, &QDoubleSpinBox::valueChanged, this, edited);
    connect(add, &QToolButton::clicked, this, [=]() {
        const int at = std::max(0, table->currentRow());
        const Row copy = (*rows)[static_cast<std::size_t>(at)];
        rows->insert(rows->begin() + at + 1, copy);
        update(at + 1);
    });
    connect(remove, &QToolButton::clicked, this, [=]() {
        const int at = std::max(0, table->currentRow());
        rows->erase(rows->begin() + at);
        update(at);
    });
    const auto move = [=](int by) {
        const int at = std::max(0, table->currentRow());
        const int to = at + by;
        if (to >= 0 && to < static_cast<int>(rows->size())) {
            std::swap((*rows)[static_cast<std::size_t>(at)], (*rows)[static_cast<std::size_t>(to)]);
            update(to);
        }
    };
    connect(up, &QToolButton::clicked, this, [move]() { move(-1); });
    connect(down, &QToolButton::clicked, this, [move]() { move(1); });
    connect(mirror, &QToolButton::clicked, this, [=]() {
        const auto half = *rows;
        rows->insert(rows->end(), half.rbegin(), half.rend());
        update(table->currentRow());
    });
    list(0);
    show();

    OnRead([rows](FeatureNode& f) {
        Layup layup;
        f.referenceFeatureIds.clear();
        for (const auto& row : *rows) {
            LayupPly ply = row.ply;
            ply.boundary = -1;
            if (!row.sketch.empty()) {
                const auto at = std::find(f.referenceFeatureIds.begin(), f.referenceFeatureIds.end(), row.sketch);
                ply.boundary = static_cast<int>(at - f.referenceFeatureIds.begin());
                if (at == f.referenceFeatureIds.end()) {
                    f.referenceFeatureIds.push_back(row.sketch);
                }
            }
            layup.plies.push_back(std::move(ply));
        }
        f.layup = std::make_shared<const Layup>(std::move(layup));
    });
    OnChange([=, this]() {
        const FeatureNode f = Read();
        const auto balance = document::BalanceOf(*f.layup);
        QStringList lines{Tr("%1 layers, %2 thick where all of them lie").arg(f.layup->plies.size()).arg(viewport::LengthText(balance.thickness, panel_.Unit()))};
        lines << (balance.isSymmetric ? Tr("Symmetric") : Tr("Not symmetric: the part can warp when it cures. Mirror makes it symmetric"));
        lines << (balance.isBalanced ? Tr("Balanced") : Tr("Not balanced: give each angle its opposite, such as 45 and -45, or the part twists under load"));
        note->setText(lines.join(QLatin1Char('\n')));
    });
}

void DesktopWorkspace::OnPlyPatterns() {
    std::vector<FeatureNode> layups;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == document::FeatureType::CompositeLayup && document::IsActive(f)) {
            layups.push_back(f);
        }
    }
    if (layups.empty()) {
        Refuse(tr("Make a composite part with the Layup command first."));
        return;
    }
    const auto focused = std::find_if(layups.begin(), layups.end(), [&](const auto& f) { return f.id == FocusedFeature().toStdString(); });

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Ply Patterns"));
    dialog.setObjectName(QStringLiteral("plyPatternsDialog"));
    dialog.resize(680, 620);
    auto* layout = new QVBoxLayout(&dialog);
    auto* which = new QComboBox(&dialog);
    which->setObjectName(QStringLiteral("layup"));
    for (const auto& f : layups) {
        which->addItem(QString::fromStdString(f.name));
    }
    which->setCurrentIndex(focused == layups.end() ? static_cast<int>(layups.size()) - 1 : static_cast<int>(focused - layups.begin()));
    which->setVisible(layups.size() > 1);
    layout->addWidget(which);
    auto* table = new QTableWidget(0, 7, &dialog);
    table->setObjectName(QStringLiteral("plyTable"));
    table->setHorizontalHeaderLabels({tr("Layer"), tr("Material"), tr("Thickness"), tr("Angle"), tr("Area (cm\u00b2)"), tr("Mass (g)"), tr("Stretch")});
    table->horizontalHeaderItem(6)->setToolTip(tr("How much the layer has to stretch or shrink at the worst place to lie on the surface"));
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    layout->addWidget(table, 1);
    auto* picture = new QLabel(&dialog);
    picture->setObjectName(QStringLiteral("plyPicture"));
    picture->setAlignment(Qt::AlignCenter);
    layout->addWidget(picture);
    auto* note = new QLabel(&dialog);
    note->setObjectName(QStringLiteral("plyNote"));
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* saveList = buttons->addButton(tr("Save List as CSV..."), QDialogButtonBox::ActionRole);
    saveList->setObjectName(QStringLiteral("savePlyList"));
    auto* savePatterns = buttons->addButton(tr("Save Patterns as DXF..."), QDialogButtonBox::ActionRole);
    savePatterns->setObjectName(QStringLiteral("savePlyPatterns"));
    savePatterns->setToolTip(tr("Saves the selected layers side by side, or all of them when none is selected"));
    layout->addWidget(buttons);

    std::vector<PlyPiece> pieces;
    const auto density = [this](const std::string& name) { return MaterialNamed(name).density; };
    const auto show = [&]() {
        const int row = table->currentRow();
        picture->clear();
        if (row < 0 || row >= static_cast<int>(pieces.size())) {
            return;
        }
        const auto& piece = pieces[static_cast<std::size_t>(row)];
        picture->setPixmap(PatternPicture(piece, dialog.palette(), devicePixelRatioF()));
        constexpr double kMuch = 0.05; // Most cloth takes more, but tape does not.
        note->setText(!piece.problem.empty()            ? tr("Layer %1: %2.").arg(piece.number).arg(QString::fromStdString(piece.problem))
                      : LargestStretch(piece) > kMuch   ? tr("The surface curves both ways, so this layer has to stretch a lot. Divide it into smaller pieces.")
                                                        : tr("The fibers run along the arrow. This side faces away from the mold."));
    };
    const auto fill = [&]() {
        const QSignalBlocker quiet(table);
        pieces.clear();
        table->setRowCount(0);
        auto found = document::PlyPiecesOf(session_, layups[static_cast<std::size_t>(which->currentIndex())]);
        saveList->setEnabled(found.ok);
        if (!found) {
            note->setText(QString::fromStdString(found.error));
            savePatterns->setEnabled(false);
            return;
        }
        pieces = std::move(found.value);
        table->setRowCount(static_cast<int>(pieces.size()));
        for (int i = 0; i < table->rowCount(); ++i) {
            const auto& piece = pieces[static_cast<std::size_t>(i)];
            const double grams = piece.area * piece.ply.thickness * density(piece.ply.material) * 1.0e-6;
            const QStringList cells{QString::number(piece.number),
                                    QString::fromStdString(piece.ply.material),
                                    viewport::LengthText(piece.ply.thickness, Unit()),
                                    AngleText(piece.ply.angle),
                                    QString::number(0.01 * piece.area, 'f', 1),
                                    QString::number(grams, 'f', 1),
                                    piece.patterns.empty() ? QStringLiteral("-") : tr("%1 %").arg(100.0 * LargestStretch(piece), 0, 'f', 1)};
            for (int column = 0; column < cells.size(); ++column) {
                table->setItem(i, column, Cell(cells[column], column != 1));
            }
        }
        savePatterns->setEnabled(std::any_of(pieces.begin(), pieces.end(), [](const auto& p) { return !p.patterns.empty(); }));
        table->setCurrentCell(0, 0, QItemSelectionModel::NoUpdate);
        show();
    };
    connect(table, &QTableWidget::currentCellChanged, &dialog, show);
    connect(which, &QComboBox::currentIndexChanged, &dialog, fill);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(saveList, &QPushButton::clicked, &dialog, [&]() {
        const QString path = files::SaveFileName(&dialog, tr("Save List"), QStringLiteral("layers.csv"), tr("Table (*.csv)"));
        if (path.isEmpty()) {
            return;
        }
        QSaveFile file(path);
        file.setDirectWriteFallback(!kCoreCanOpenPickedFiles);
        const auto text = QByteArray::fromStdString(document::PlyListCsv(pieces, density));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
            QMessageBox::warning(&dialog, tr("Save List"), tr("The file could not be written: %1").arg(file.errorString()));
            return;
        }
        emit StatusMessage(tr("Saved the list of layers."));
    });
    connect(savePatterns, &QPushButton::clicked, &dialog, [&]() {
        std::vector<const PlyPiece*> chosen;
        const auto selected = table->selectionModel()->selectedRows();
        for (int i = 0; i < table->rowCount(); ++i) {
            const auto& piece = pieces[static_cast<std::size_t>(i)];
            if (!piece.patterns.empty() && (selected.isEmpty() || table->selectionModel()->isRowSelected(i))) {
                chosen.push_back(&piece);
            }
        }
        if (chosen.empty()) {
            QMessageBox::warning(&dialog, tr("Save Patterns"), tr("The selected layers cannot be laid flat."));
            return;
        }
        const QString path = files::SaveFileName(&dialog, tr("Save Patterns"), QStringLiteral("layers.dxf"), tr("DXF Files (*.dxf)"));
        if (path.isEmpty()) {
            return;
        }
        const auto saved = WritePickedFile(path, [&](const std::filesystem::path& file) {
            return io::IoPipeline::ExportDrawingDxf(PatternDrawing(chosen), file);
        });
        if (!saved) {
            QMessageBox::warning(&dialog, tr("Save Patterns"), QString::fromStdString(saved.error));
            return;
        }
        emit StatusMessage(tr("Saved the patterns of %1 layers.").arg(chosen.size()));
    });
    fill();
    dialog.exec();
}

} // namespace spark3d::ui::desktop
