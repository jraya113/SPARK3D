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

/// The questions of a composite layup
class LayupForm final : public QObject {
public:
    explicit LayupForm(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    void BuildTable();
    void BuildButtons();
    void AskLayer();
    void List(int selected);
    void Show();
    void Update(int selected);
    void OnEdited();
    void ConnectTable();
    void ReadLayers(FeatureNode& f, const std::shared_ptr<std::vector<Row>>& rows);

    FeatureForm& form_;
    std::shared_ptr<std::vector<Row>> rows_;
    QTableWidget* table_ = nullptr;
    QToolButton* add_ = nullptr;
    QToolButton* remove_ = nullptr;
    QToolButton* up_ = nullptr;
    QToolButton* down_ = nullptr;
    QToolButton* mirror_ = nullptr;
    QComboBox* material_ = nullptr;
    ValueBox* thickness_ = nullptr;
    ValueBox* angle_ = nullptr;
    QComboBox* outline_ = nullptr;
    QLabel* note_ = nullptr;
};

void LayupForm::Run() {
    form_.TargetFaces(form_.Tr("Faces:"), form_.Tr("Select the faces that the layers lie on"));
    form_.Check(param::kFlipped, "flipped", form_.Tr("To the other side"));
    form_.Choice(param::kAxis, "axis", form_.Tr("0 degrees along:"), {form_.Tr("X axis"), form_.Tr("Y axis"), form_.Tr("Z axis")}, 0);

    BuildTable();

    BuildButtons();

    AskLayer();

    ConnectTable();

    form_.OnRead([this, rows = rows_](FeatureNode& f) { ReadLayers(f, rows); });
    form_.OnChange([this]() {
        const FeatureNode f = form_.Read();
        const auto balance = document::BalanceOf(*f.layup);
        QStringList lines{form_.Tr("%1 layers, %2 thick where all of them lie")
                              .arg(f.layup->plies.size())
                              .arg(viewport::LengthText(balance.thickness, form_.panel_.Unit()))};
        lines << (balance.isSymmetric ? form_.Tr("Symmetric")
                                      : form_.Tr("Not symmetric: the part can warp when it cures. Mirror makes it symmetric"));
        lines << (balance.isBalanced
                      ? form_.Tr("Balanced")
                      : form_.Tr(
                            "Not balanced: give each angle its opposite, such as 45 and -45, or the part twists under load"));
        note_->setText(lines.join(QLatin1Char('\n')));
    });
}

void LayupForm::BuildTable() {
    rows_ = std::make_shared<std::vector<Row>>();
    if (form_.start_.layup) {
        for (const auto& ply : form_.start_.layup->plies) {
            const auto at = static_cast<std::size_t>(ply.boundary);
            rows_->push_back({ply, ply.boundary >= 0 && at < form_.start_.referenceFeatureIds.size()
                                       ? form_.start_.referenceFeatureIds[at]
                                       : std::string()});
        }
    }
    if (rows_->empty()) {
        rows_->push_back({{kUsualMaterial, 0.25, 0.0, -1}, {}});
    }
    table_ = new QTableWidget(0, 4, &form_.panel_);
    table_->setObjectName(QStringLiteral("plies"));
    table_->setHorizontalHeaderLabels({form_.Tr("Material"),
                                       viewport::LengthText(0.0, form_.panel_.Unit()).section(QLatin1Char(' '), -1),
                                       form_.Tr("Angle"), form_.Tr("Outline")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setMinimumHeight(150);
    table_->setWordWrap(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    form_.panel_.AddWidget(table_);
}

void LayupForm::BuildButtons() {
    auto* bar = new QWidget(&form_.panel_);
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
    add_ = tool("addPly", form_.Tr("Add"), form_.Tr("Adds a layer on top of the selected one"));
    remove_ = tool("removePly", form_.Tr("Remove"), form_.Tr("Removes the selected layer"));
    up_ = tool("plyUp", form_.Tr("Up"), form_.Tr("Moves the layer towards the mold"));
    down_ = tool("plyDown", form_.Tr("Down"), form_.Tr("Moves the layer away from the mold"));
    mirror_ = tool("mirrorPlies", form_.Tr("Mirror"), form_.Tr("Adds the same layers in the opposite order"));
    line->addStretch(1);
    form_.panel_.AddWidget(bar);
}

void LayupForm::AskLayer() {
    material_ = form_.panel_.AddChoice(QStringLiteral("plyMaterial"), form_.Tr("Material:"), {});
    for (const auto& known : materials::Library()) {
        if (known.category == "Composite") {
            material_->addItem(QString::fromStdString(known.name));
        }
    }
    for (const auto& row : *rows_) { // Such as a material of the user
        if (const auto name = QString::fromStdString(row.ply.material); material_->findText(name) < 0) {
            material_->addItem(name);
        }
    }
    thickness_ = form_.panel_.AddLength(QStringLiteral("plyThickness"), form_.Tr("Thickness:"), 0.25, 0.001, 100.0);
    angle_ = form_.panel_.AddAngle(QStringLiteral("plyAngle"), form_.Tr("Fiber angle:"), 0.0, -180.0, 180.0);
    outline_ = form_.panel_.AddChoice(QStringLiteral("plyOutline"), form_.Tr("Outline:"), {form_.Tr("All of the faces")});
    outline_->setItemData(0, QString());
    form_.workspace_.AddReferences(outline_, FeatureForm::FeatureType::Sketch);
    note_ = form_.panel_.AddNote(QStringLiteral("facts"));
}

void LayupForm::List(int selected) {
    const QSignalBlocker quiet(table_);
    table_->setRowCount(static_cast<int>(rows_->size()));
    for (int i = 0; i < table_->rowCount(); ++i) {
        const auto& row = (*rows_)[static_cast<std::size_t>(i)];
        const auto where = outline_->findData(QString::fromStdString(row.sketch));
        table_->setItem(i, 0, Cell(QString::fromStdString(row.ply.material), false));
        table_->setItem(i, 1, Cell(viewport::LengthText(row.ply.thickness, form_.panel_.Unit()).section(QLatin1Char(' '), 0, 0), true));
        table_->setItem(i, 2, Cell(AngleText(row.ply.angle), true));
        table_->setItem(i, 3, Cell(row.sketch.empty() ? form_.Tr("All") : where < 0 ? form_.Tr("Missing")
                                                                                    : outline_->itemText(where),
                                   false));
    }
    table_->setCurrentCell(std::clamp(selected, 0, table_->rowCount() - 1), 0);
}

void LayupForm::Show() {
    // The selected layer in the fields below
    const auto at = static_cast<std::size_t>(std::max(0, table_->currentRow()));
    const Row& row = (*rows_)[at];
    const QSignalBlocker one(material_), two(thickness_), three(angle_), four(outline_);
    material_->setCurrentIndex(material_->findText(QString::fromStdString(row.ply.material)));
    thickness_->setValue(row.ply.thickness);
    angle_->setValue(row.ply.angle);
    outline_->setCurrentIndex(outline_->findData(QString::fromStdString(row.sketch)));
    remove_->setEnabled(rows_->size() > 1);
    up_->setEnabled(at > 0);
    down_->setEnabled(at + 1 < rows_->size());
    add_->setEnabled(rows_->size() < document::kMostPlies);
    mirror_->setEnabled(2 * rows_->size() <= document::kMostPlies);
}

void LayupForm::Update(int selected) {
    List(selected);
    Show();
    form_.Changed();
}

void LayupForm::OnEdited() {
    Row& row = (*rows_)[static_cast<std::size_t>(std::max(0, table_->currentRow()))];
    const Row before = row;
    row.ply.material = material_->currentText().toStdString();
    row.ply.thickness = thickness_->value();
    row.ply.angle = angle_->value();
    if (outline_->currentIndex() >= 0) {
        row.sketch = outline_->currentData().toString().toStdString();
    }
    if (row.ply != before.ply || row.sketch != before.sketch) {
        Update(table_->currentRow());
    }
}

void LayupForm::ConnectTable() {
    QObject::connect(table_, &QTableWidget::currentCellChanged, &form_, [this](int row) {
        if (row >= 0) {
            Show();
        }
    });
    QObject::connect(material_, &QComboBox::currentIndexChanged, &form_, [this]() { OnEdited(); });
    QObject::connect(outline_, &QComboBox::currentIndexChanged, &form_, [this]() { OnEdited(); });
    QObject::connect(thickness_, &QDoubleSpinBox::valueChanged, &form_, [this]() { OnEdited(); });
    QObject::connect(angle_, &QDoubleSpinBox::valueChanged, &form_, [this]() { OnEdited(); });
    QObject::connect(add_, &QToolButton::clicked, &form_, [this]() {
        const int at = std::max(0, table_->currentRow());
        const Row copy = (*rows_)[static_cast<std::size_t>(at)];
        rows_->insert(rows_->begin() + at + 1, copy);
        Update(at + 1);
    });
    QObject::connect(remove_, &QToolButton::clicked, &form_, [this]() {
        const int at = std::max(0, table_->currentRow());
        rows_->erase(rows_->begin() + at);
        Update(at);
    });
    const auto move = [this](int by) {
        const int at = std::max(0, table_->currentRow());
        const int to = at + by;
        if (to >= 0 && to < static_cast<int>(rows_->size())) {
            std::swap((*rows_)[static_cast<std::size_t>(at)], (*rows_)[static_cast<std::size_t>(to)]);
            Update(to);
        }
    };
    QObject::connect(up_, &QToolButton::clicked, &form_, [move]() { move(-1); });
    QObject::connect(down_, &QToolButton::clicked, &form_, [move]() { move(1); });
    QObject::connect(mirror_, &QToolButton::clicked, &form_, [this]() {
        const auto half = *rows_;
        rows_->insert(rows_->end(), half.rbegin(), half.rend());
        Update(table_->currentRow());
    });
    List(0);
    Show();
}

void LayupForm::ReadLayers(FeatureNode& f, const std::shared_ptr<std::vector<Row>>& rows) {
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
}

void FeatureForm::CompositeLayup() {
    (new LayupForm(*this))->Run();
}

/// The window with the cut patterns of layers
class PlyPatternWindow {
public:
    PlyPatternWindow(DesktopWorkspace& workspace, std::vector<FeatureNode>& layups,
                     const std::vector<FeatureNode>::const_iterator& focused)
        : workspace_(workspace), layups_(layups), focused_(focused) {}

    void Run();

private:
    void BuildWindow();
    double Density(const std::string& name);
    void Show();
    void Fill();
    void OnSaveList();
    void OnSavePatterns();

    DesktopWorkspace& workspace_;
    std::vector<FeatureNode>& layups_;
    const std::vector<FeatureNode>::const_iterator& focused_;
    QDialog dialog_{&workspace_};
    QComboBox* which_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* picture_ = nullptr;
    QLabel* note_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QPushButton* saveList_ = nullptr;
    QPushButton* savePatterns_ = nullptr;
    std::vector<PlyPiece> pieces_;
};

void PlyPatternWindow::Run() {
    BuildWindow();

    QObject::connect(table_, &QTableWidget::currentCellChanged, &dialog_, [this]() { Show(); });
    QObject::connect(which_, &QComboBox::currentIndexChanged, &dialog_, [this]() { Fill(); });
    QObject::connect(buttons_, &QDialogButtonBox::rejected, &dialog_, &QDialog::reject);
    QObject::connect(saveList_, &QPushButton::clicked, &dialog_, [this] { OnSaveList(); });
    QObject::connect(savePatterns_, &QPushButton::clicked, &dialog_, [this] { OnSavePatterns(); });
    Fill();
    dialog_.exec();
}

void PlyPatternWindow::BuildWindow() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Ply Patterns"));
    dialog_.setObjectName(QStringLiteral("plyPatternsDialog"));
    dialog_.resize(680, 620);
    auto* layout = new QVBoxLayout(&dialog_);
    which_ = new QComboBox(&dialog_);
    which_->setObjectName(QStringLiteral("layup"));
    for (const auto& f : layups_) {
        which_->addItem(QString::fromStdString(f.name));
    }
    which_->setCurrentIndex(focused_ == layups_.end() ? static_cast<int>(layups_.size()) - 1 : static_cast<int>(focused_ - layups_.begin()));
    which_->setVisible(layups_.size() > 1);
    layout->addWidget(which_);
    table_ = new QTableWidget(0, 7, &dialog_);
    table_->setObjectName(QStringLiteral("plyTable"));
    table_->setHorizontalHeaderLabels({DesktopWorkspace::tr("Layer"), DesktopWorkspace::tr("Material"),
                                       DesktopWorkspace::tr("Thickness"), DesktopWorkspace::tr("Angle"),
                                       DesktopWorkspace::tr("Area (cm\u00b2)"), DesktopWorkspace::tr("Mass (g)"),
                                       DesktopWorkspace::tr("Stretch")});
    table_->horizontalHeaderItem(6)->setToolTip(
        DesktopWorkspace::tr("How much the layer has to stretch or shrink at the worst place to lie on the surface"));
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    layout->addWidget(table_, 1);
    picture_ = new QLabel(&dialog_);
    picture_->setObjectName(QStringLiteral("plyPicture"));
    picture_->setAlignment(Qt::AlignCenter);
    layout->addWidget(picture_);
    note_ = new QLabel(&dialog_);
    note_->setObjectName(QStringLiteral("plyNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);
    layout->addWidget(note_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Close, &dialog_);
    saveList_ = buttons_->addButton(DesktopWorkspace::tr("Save List as CSV..."), QDialogButtonBox::ActionRole);
    saveList_->setObjectName(QStringLiteral("savePlyList"));
    savePatterns_ = buttons_->addButton(DesktopWorkspace::tr("Save Patterns as DXF..."), QDialogButtonBox::ActionRole);
    savePatterns_->setObjectName(QStringLiteral("savePlyPatterns"));
    savePatterns_->setToolTip(DesktopWorkspace::tr("Saves the selected layers side by side, or all of them when none is selected"));
    layout->addWidget(buttons_);
}

double PlyPatternWindow::Density(const std::string& name) {
    return workspace_.MaterialNamed(name).density;
}

void PlyPatternWindow::Show() {
    const int row = table_->currentRow();
    picture_->clear();
    if (row < 0 || row >= static_cast<int>(pieces_.size())) {
        return;
    }
    const auto& piece = pieces_[static_cast<std::size_t>(row)];
    picture_->setPixmap(PatternPicture(piece, dialog_.palette(), workspace_.devicePixelRatioF()));
    constexpr double kMuch = 0.05; // Most cloth takes more, but tape does not.
    note_->setText(!piece.problem.empty()
                       ? DesktopWorkspace::tr("Layer %1: %2.").arg(piece.number).arg(QString::fromStdString(piece.problem))
                   : LargestStretch(piece) > kMuch
                       ? DesktopWorkspace::tr(
                             "The surface curves both ways, so this layer has to stretch a lot. Divide it into smaller pieces.")
                       : DesktopWorkspace::tr("The fibers run along the arrow. This side faces away from the mold."));
}

void PlyPatternWindow::Fill() {
    const QSignalBlocker quiet(table_);
    pieces_.clear();
    table_->setRowCount(0);
    auto found = document::PlyPiecesOf(workspace_.session_, layups_[static_cast<std::size_t>(which_->currentIndex())]);
    saveList_->setEnabled(found.ok);
    if (!found) {
        note_->setText(QString::fromStdString(found.error));
        savePatterns_->setEnabled(false);
        return;
    }
    pieces_ = std::move(found.value);
    table_->setRowCount(static_cast<int>(pieces_.size()));
    for (int i = 0; i < table_->rowCount(); ++i) {
        const auto& piece = pieces_[static_cast<std::size_t>(i)];
        const double grams = piece.area * piece.ply.thickness * Density(piece.ply.material) * 1.0e-6;
        const QStringList cells{QString::number(piece.number),
                                QString::fromStdString(piece.ply.material),
                                viewport::LengthText(piece.ply.thickness, workspace_.Unit()),
                                AngleText(piece.ply.angle),
                                QString::number(0.01 * piece.area, 'f', 1),
                                QString::number(grams, 'f', 1),
                                piece.patterns.empty()
                                    ? QStringLiteral("-")
                                    : DesktopWorkspace::tr("%1 %").arg(100.0 * LargestStretch(piece), 0, 'f', 1)};
        for (int column = 0; column < cells.size(); ++column) {
            table_->setItem(i, column, Cell(cells[column], column != 1));
        }
    }
    savePatterns_->setEnabled(std::any_of(pieces_.begin(), pieces_.end(), [](const auto& p) { return !p.patterns.empty(); }));
    table_->setCurrentCell(0, 0, QItemSelectionModel::NoUpdate);
    Show();
}

void PlyPatternWindow::OnSaveList() {
    const QString path = files::SaveFileName(&dialog_, DesktopWorkspace::tr("Save List"), QStringLiteral("layers.csv"),
                                             DesktopWorkspace::tr("Table (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    const auto text = QByteArray::fromStdString(document::PlyListCsv(pieces_, [this](const std::string& name) { return Density(name); }));
    if (const auto written = WritePickedText(path, text); !written) {
        QMessageBox::warning(
            &dialog_, DesktopWorkspace::tr("Save List"),
            DesktopWorkspace::tr("The file could not be written: %1").arg(QString::fromStdString(written.error)));
        return;
    }
    emit workspace_.StatusMessage(DesktopWorkspace::tr("Saved the list of layers."));
}

void PlyPatternWindow::OnSavePatterns() {
    std::vector<const PlyPiece*> chosen;
    const auto selected = table_->selectionModel()->selectedRows();
    for (int i = 0; i < table_->rowCount(); ++i) {
        const auto& piece = pieces_[static_cast<std::size_t>(i)];
        if (!piece.patterns.empty() && (selected.isEmpty() || table_->selectionModel()->isRowSelected(i))) {
            chosen.push_back(&piece);
        }
    }
    if (chosen.empty()) {
        QMessageBox::warning(&dialog_, DesktopWorkspace::tr("Save Patterns"), DesktopWorkspace::tr("The selected layers cannot be laid flat."));
        return;
    }
    const QString path = files::SaveFileName(&dialog_, DesktopWorkspace::tr("Save Patterns"), QStringLiteral("layers.dxf"),
                                             DesktopWorkspace::tr("DXF Files (*.dxf)"));
    if (path.isEmpty()) {
        return;
    }
    const auto saved = WritePickedFile(path, [&](const std::filesystem::path& file) {
        return io::IoPipeline::ExportDrawingDxf(PatternDrawing(chosen), file);
    });
    if (!saved) {
        QMessageBox::warning(&dialog_, DesktopWorkspace::tr("Save Patterns"), QString::fromStdString(saved.error));
        return;
    }
    emit workspace_.StatusMessage(DesktopWorkspace::tr("Saved the patterns of %1 layers.").arg(chosen.size()));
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
    PlyPatternWindow(*this, layups, focused).Run();
}

} // namespace spark3d::ui::desktop
