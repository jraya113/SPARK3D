#include "new_drawing_dialog.hpp"

#include "settings.hpp"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace spark3d::ui::desktop {

using document::LengthUnit;
using drawing::Drawing;

namespace {

constexpr int kOwn = 1000;
constexpr auto kMetricPaper = "newDrawingPaperMetric"; // Name of the size that was chosen last
constexpr auto kInchPaper = "newDrawingPaperInch";
constexpr auto kUprightPaper = "newDrawingUpright";

bool IsInch(const drawing::SheetSize& size) { return std::string_view(size.name).starts_with("ANSI"); }

/// The sheets of one kind next to each other, at the same scale, with a frame and a title block.
QIcon PaperIcon(double width, double height, double largest, int side, double ratio) {
    QPixmap picture(QSize(side, side) * ratio);
    picture.setDevicePixelRatio(ratio);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    // The largest is seventeen times as large as the smallest, so that the root of the size is shown.
    const double scale = (side - 6.0) / std::sqrt(largest) / std::sqrt(std::max(width, height));
    const QSizeF size(width * scale, height * scale);
    const QRectF sheet(QPointF(0.5 * (side - size.width()), 0.5 * (side - size.height())), size);
    painter.fillRect(sheet.translated(1.5, 1.5), QColor(0, 0, 0, 60));
    painter.setPen(QPen(QColor(0x4a, 0x55, 0x63), 1.0));
    painter.setBrush(Qt::white);
    painter.drawRect(sheet);
    const QRectF frame = sheet.adjusted(3, 3, -3, -3);
    painter.drawRect(frame);
    const QSizeF block(std::min(0.5 * frame.width(), 22.0), std::min(0.28 * frame.height(), 10.0));
    painter.setBrush(QColor(0xcf, 0xe4, 0xfb));
    painter.drawRect(QRectF(frame.bottomRight() - QPointF(block.width(), block.height()), block));
    return picture;
}

QString SizeText(double width, double height, bool inch) {
    const auto number = [inch](double value) { return QString::number(inch ? value / 25.4 : value, 'f', inch ? 1 : 0); };
    QString text = number(width) + QStringLiteral(" \u00d7 ") + number(height);
    return text.remove(QStringLiteral(".0")) + (inch ? QStringLiteral(" in") : QStringLiteral(" mm"));
}

} // namespace

NewDrawingDialog::NewDrawingDialog(const Drawing& usual, std::optional<Drawing> own, LengthUnit unit, bool asksForUnit, bool byTouch, QWidget* parent)
    : QDialog(parent), usual_(usual), own_(std::move(own)), byTouch_(byTouch) {
    setObjectName(QStringLiteral("newDocumentDialog"));
    setWindowTitle(tr("New Drawing"));
    auto* column = new QVBoxLayout(this);
    column->setSpacing(12);

    auto* kinds = new QHBoxLayout();
    auto* kindGroup = new QButtonGroup(this);
    metric_ = new QRadioButton(asksForUnit ? tr("Metric (millimeters)") : tr("Metric paper"), this);
    metric_->setObjectName(QStringLiteral("metric"));
    inch_ = new QRadioButton(asksForUnit ? tr("Inch") : tr("Inch paper"), this);
    inch_->setObjectName(QStringLiteral("inch"));
    (unit == LengthUnit::Inch ? inch_ : metric_)->setChecked(true);
    for (auto* kind : {metric_, inch_}) {
        kindGroup->addButton(kind);
        kinds->addWidget(kind);
    }
    kinds->addStretch();
    column->addLayout(kinds);

    grid_ = new QGridLayout();
    grid_->setSpacing(6);
    column->addLayout(grid_);
    column->addSpacing(8);
    sizes_ = new QButtonGroup(this);

    auto* form = new QFormLayout();
    auto* ways = new QHBoxLayout();
    auto* wayGroup = new QButtonGroup(this);
    level_ = new QRadioButton(tr("Landscape"), this);
    level_->setObjectName(QStringLiteral("landscape"));
    upright_ = new QRadioButton(tr("Portrait"), this);
    upright_->setObjectName(QStringLiteral("portrait"));
    (Settings().value(QLatin1String(kUprightPaper), false).toBool() ? upright_ : level_)->setChecked(true);
    for (auto* way : {level_, upright_}) {
        wayGroup->addButton(way);
        ways->addWidget(way);
    }
    ways->addStretch();
    form->addRow(tr("Orientation:"), ways);
    standard_ = new QComboBox(this);
    standard_->setObjectName(QStringLiteral("standard"));
    standard_->addItems({tr("ASME Y14.5, third angle projection"), tr("ISO, first angle projection"), tr("ISO, third angle projection")});
    standard_->setCurrentIndex(usual_.standard == drawing::DimensionStandard::Asme ? 0 : usual_.projection == drawing::Projection::FirstAngle ? 1 : 2);
    form->addRow(tr("Standard:"), standard_);
    column->addLayout(form);

    auto* note = new QLabel(asksForUnit ? tr("The paper can be changed later with Sheet Setup.")
                            : unit == LengthUnit::Inch ? tr("Dimensions are in inches, like the model. The paper can be changed later with Sheet Setup.")
                                                       : tr("Dimensions are in millimeters, like the model. The paper can be changed later with Sheet Setup."),
                            this);
    note->setWordWrap(true);
    column->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Create"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        const int chosen = sizes_->checkedId();
        if (chosen != kOwn) {
            auto settings = Settings();
            settings.setValue(QLatin1String(inch_->isChecked() ? kInchPaper : kMetricPaper), QString::fromLatin1(drawing::kSheetSizes[static_cast<std::size_t>(chosen)].name));
            settings.setValue(QLatin1String(kUprightPaper), upright_->isChecked());
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    column->addWidget(buttons);

    ShowSizes();
    connect(metric_, &QRadioButton::toggled, this, &NewDrawingDialog::ShowSizes);
    connect(upright_, &QRadioButton::toggled, this, &NewDrawingDialog::Refresh);
    connect(sizes_, &QButtonGroup::idToggled, this, &NewDrawingDialog::Refresh);
}

void NewDrawingDialog::ShowSizes() {
    for (auto* old : sizes_->buttons()) {
        sizes_->removeButton(old);
        delete old;
    }
    const bool isInch = inch_->isChecked();
    const auto add = [this](int id, const QString& name) {
        auto* tile = new QToolButton(this);
        tile->setObjectName(name);
        tile->setCheckable(true);
        tile->setAutoRaise(true);
        tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        const int side = byTouch_ ? 96 : 72;
        tile->setIconSize({side, side});
        tile->setMinimumSize(side + 36, side + 48);
        connect(tile, &QToolButton::pressed, tile, [tile]() { tile->setFocus(); });
        sizes_->addButton(tile, id);
        grid_->addWidget(tile, 0, static_cast<int>(sizes_->buttons().size()) - 1);
    };
    int first = -1;
    int usual = -1;
    const QString last = Settings().value(QLatin1String(isInch ? kInchPaper : kMetricPaper), isInch ? QStringLiteral("ANSI B") : QStringLiteral("A3")).toString();
    if (own_) {
        add(kOwn, QStringLiteral("paperOwn"));
        first = kOwn;
    }
    for (std::size_t i = 0; i < drawing::kSheetSizes.size(); ++i) {
        const auto& size = drawing::kSheetSizes[i];
        if (IsInch(size) != isInch || size.width < size.height) {
            continue; // Portrait is a choice of its own.
        }
        const QString name = QString::fromLatin1(size.name);
        add(static_cast<int>(i), QStringLiteral("paper") + QString(name).remove(QLatin1Char(' ')));
        usual = name == last || usual < 0 ? static_cast<int>(i) : usual;
    }
    sizes_->button(first >= 0 ? first : usual)->setChecked(true);
    Refresh();
}

void NewDrawingDialog::Refresh() {
    double largest = 1.0;
    for (const auto& size : drawing::kSheetSizes) {
        if (IsInch(size) == inch_->isChecked()) {
            largest = std::max(largest, size.width);
        }
    }
    const int side = byTouch_ ? 96 : 72;
    for (auto* button : sizes_->buttons()) {
        const int id = sizes_->id(button);
        double width = 0.0;
        double height = 0.0;
        QString name;
        if (id == kOwn) {
            width = own_->sheets.front().width;
            height = own_->sheets.front().height;
            name = tr("My template");
        } else {
            const auto& size = drawing::kSheetSizes[static_cast<std::size_t>(id)];
            width = upright_->isChecked() ? size.height : size.width;
            height = upright_->isChecked() ? size.width : size.height;
            name = QString::fromLatin1(size.name);
        }
        button->setIcon(PaperIcon(width, height, std::max({largest, width, height}), side, devicePixelRatioF()));
        button->setText(name + QLatin1Char('\n') + SizeText(width, height, inch_->isChecked()));
    }
    // A template has all of this already.
    const bool isOwn = sizes_->checkedId() == kOwn;
    for (QWidget* choice : {static_cast<QWidget*>(level_), static_cast<QWidget*>(upright_), static_cast<QWidget*>(standard_)}) {
        choice->setEnabled(!isOwn);
    }
}

LengthUnit NewDrawingDialog::Unit() const {
    return inch_->isChecked() ? LengthUnit::Inch : LengthUnit::Millimeter;
}

Drawing NewDrawingDialog::Chosen() const {
    const int id = sizes_->checkedId();
    if (id == kOwn) {
        return *own_;
    }
    Drawing out = drawing::NewDrawing();
    const auto& size = drawing::kSheetSizes[static_cast<std::size_t>(id)];
    auto& sheet = out.sheets.front();
    sheet.width = upright_->isChecked() ? size.height : size.width;
    sheet.height = upright_->isChecked() ? size.width : size.height;
    out.standard = standard_->currentIndex() == 0 ? drawing::DimensionStandard::Asme : drawing::DimensionStandard::Iso;
    out.projection = standard_->currentIndex() == 1 ? drawing::Projection::FirstAngle : drawing::Projection::ThirdAngle;
    return out;
}

} // namespace spark3d::ui::desktop
