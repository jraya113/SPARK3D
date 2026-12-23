#include "flat_pattern_window.hpp"

#include "theme.hpp"

#include "spark3d/viewport/measurement.hpp"
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

FlatPatternView::FlatPatternView(sheetmetal::FlatPattern pattern, QWidget* parent)
    : QWidget(parent),
      pattern_(std::move(pattern)) {
    setObjectName(QStringLiteral("flatPatternView"));
    setMinimumSize(320, 200);
}

void FlatPatternView::Highlight(int bend) {
    highlighted_ = bend;
    update();
}

void FlatPatternView::paintEvent(QPaintEvent*) {
    const Theme& theme = CurrentTheme();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), theme.field);

    constexpr double kMargin = 24.0;
    const double scale = std::min((width() - 2.0 * kMargin) / std::max(pattern_.lengthMm, 1.0e-6),
                                  (height() - 2.0 * kMargin) / std::max(pattern_.widthMm, 1.0e-6));
    const QPointF corner(0.5 * (width() - scale * pattern_.lengthMm), 0.5 * (height() + scale * pattern_.widthMm));
    const auto place = [&](const kernel::Vec2& p) { return QPointF(corner.x() + scale * p.u, corner.y() - scale * p.v); };
    const auto draw = [&](const kernel::ProfileCurve& curve) {
        const auto points = kernel::SampleCurve(curve);
        QPainterPath path;
        for (std::size_t i = 0; i < points.size(); ++i) {
            i == 0 ? path.moveTo(place(points[i])) : path.lineTo(place(points[i]));
        }
        painter.drawPath(path);
    };

    painter.setPen(QPen(theme.text, 1.6));
    std::for_each(pattern_.outline.begin(), pattern_.outline.end(), draw);
    painter.setPen(QPen(theme.faintText, 1.0));
    std::for_each(pattern_.forms.begin(), pattern_.forms.end(), draw);
    for (std::size_t i = 0; i < pattern_.bends.size(); ++i) {
        const auto& bend = pattern_.bends[i];
        const bool isChosen = static_cast<int>(i) == highlighted_;
        // Up and down differ in their dashes too, not only in their color.
        const QColor color = bend.up ? theme.accent : theme.error;
        painter.setPen(QPen(color, isChosen ? 3.0 : 1.3, bend.up ? Qt::DashLine : Qt::DashDotLine));
        for (const auto& [a, b] : bend.lines) {
            painter.drawLine(place(a), place(b));
        }
    }
}

FlatPatternWindow::FlatPatternWindow(const sheetmetal::FlatPattern& pattern, document::LengthUnit unit, const std::function<void()>& exportDxf,
                                     QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("flatPatternWindow"));
    setWindowTitle(tr("Flat Pattern"));
    setStyleSheet(PanelStyle(CurrentTheme()));

    auto* layout = new QVBoxLayout(this);
    auto* size = new QLabel(tr("%1 × %2 mm, %3 mm thick, %4 cm²")
                                .arg(pattern.lengthMm, 0, 'f', 2)
                                .arg(pattern.widthMm, 0, 'f', 2)
                                .arg(pattern.thicknessMm, 0, 'f', 2)
                                .arg(pattern.areaMm2 / 100.0, 0, 'f', 1),
                            this);
    size->setObjectName(QStringLiteral("flatPatternSize"));
    size->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(size);
    auto* view = new FlatPatternView(pattern, this);
    layout->addWidget(view, 1);

    auto* table = new QTableWidget(static_cast<int>(pattern.bends.size()), 7, this);
    table->setObjectName(QStringLiteral("bendTable"));
    table->setHorizontalHeaderLabels({tr("Bend"), tr("Direction"), tr("Angle"), tr("Radius"), tr("K-factor"),
                                      tr("Allowance"), tr("Deduction")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setMaximumHeight(180);
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto& bend = pattern.bends[static_cast<std::size_t>(row)];
        const QStringList cells{QString::fromStdString(bend.id),
                                bend.up ? tr("Up") : tr("Down"),
                                tr("%1°").arg(bend.angleDeg, 0, 'f', 1),
                                viewport::LengthText(bend.radiusMm, unit, 2),
                                QString::number(bend.kFactor, 'f', 2),
                                viewport::LengthText(bend.bendAllowanceMm, unit, 3),
                                viewport::LengthText(bend.bendDeductionMm, unit, 3)};
        for (int column = 0; column < cells.size(); ++column) {
            table->setItem(row, column, new QTableWidgetItem(cells[column]));
        }
    }
    table->setVisible(!pattern.bends.empty());
    connect(table, &QTableWidget::currentCellChanged, view, [view](int row) { view->Highlight(row); });
    layout->addWidget(table);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* save = buttons->addButton(tr("Export DXF…"), QDialogButtonBox::ActionRole);
    connect(save, &QPushButton::clicked, this, [exportDxf]() { exportDxf(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

} // namespace spark3d::ui::desktop
