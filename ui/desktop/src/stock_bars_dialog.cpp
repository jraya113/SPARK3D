#include "stock_bars_dialog.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "value_box.hpp"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kLengthKey = "stockBars/length";
constexpr const char* kBladeKey = "stockBars/blade";
constexpr const char* kTrimKey = "stockBars/trim";
constexpr const char* kOwnLengthsKey = "stockBars/ownLengths"; // By section
constexpr double kLongestBar = 100000.0;
constexpr double kSame = 1.0e-6;

enum BuyColumn { SectionColumn,
                 LengthColumn,
                 CountColumn,
                 UsedColumn };

/// A bar to scale, with its pieces and what is left.
class BarPicture final : public QWidget {
public:
    BarPicture(generators::StockBar bar, double longest, QWidget* parent) : QWidget(parent), bar_(std::move(bar)), longest_(longest) {}

protected:
    void paintEvent(QPaintEvent* event) override {
        static_cast<void>(event);
        QPainter painter(this);
        constexpr double kMargin = 4.0;
        const double scale = (width() - 2.0 * kMargin) / longest_;
        const QRectF whole(kMargin, kMargin, bar_.length * scale, height() - 2.0 * kMargin);
        painter.setPen(palette().color(QPalette::Mid));
        painter.setBrush(QBrush(palette().color(QPalette::Mid), Qt::BDiagPattern)); // What is left
        painter.drawRect(whole);
        const QColor fill = palette().color(QPalette::Highlight);
        painter.setBrush(fill);
        double used = 0.0;
        int count = 0;
        for (const auto& piece : bar_.pieces) {
            used += piece.quantity * piece.length;
            count += piece.quantity;
        }
        // The gaps between the pieces are the cuts. They are drawn wide enough to be seen.
        double at = whole.left();
        const double room = whole.width() - bar_.left * scale;
        const double gap = std::max(1.0, (room - used * scale) / std::max(1, count));
        const double shrink = (room - gap * count) / (used * scale);
        for (const auto& piece : bar_.pieces) {
            for (int i = 0; i < piece.quantity; ++i) {
                const QRectF box(at, whole.top(), piece.length * scale * shrink, whole.height());
                painter.fillRect(box, fill);
                const QString number = QString::number(piece.item + 1);
                if (painter.fontMetrics().horizontalAdvance(number) + 4 < box.width()) {
                    painter.setPen(palette().color(QPalette::HighlightedText));
                    painter.drawText(box, Qt::AlignCenter, number);
                }
                at += box.width() + gap;
            }
        }
    }

private:
    generators::StockBar bar_;
    double longest_;
};

QTableWidget* MakeTable(const QString& name, const QStringList& headings, QWidget* parent) {
    auto* table = new QTableWidget(0, static_cast<int>(headings.size()), parent);
    table->setObjectName(name);
    table->setHorizontalHeaderLabels(headings);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    return table;
}

void SetCell(QTableWidget* table, int row, int column, const QString& text, bool isNumber = true) {
    auto* cell = new QTableWidgetItem(text);
    if (isNumber) {
        cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    table->setItem(row, column, cell);
}

} // namespace

StockBarsDialog::StockBarsDialog(std::vector<document::CutListRow> rows, document::LengthUnit unit, QWidget* parent)
    : QDialog(parent), rows_(std::move(rows)), pieces_(document::BarPiecesOf(rows_)), unit_(unit) {
    setObjectName(QStringLiteral("stockBarsDialog"));
    setWindowTitle(tr("Stock Bars"));
    resize(820, 560);
    for (const auto& piece : pieces_) {
        if (std::find(sections_.begin(), sections_.end(), piece.section) == sections_.end()) {
            sections_.push_back(piece.section);
        }
    }
    const auto settings = Settings();
    const bool isInch = unit_ == document::LengthUnit::Inch;
    const double usual = isInch ? 6096.0 : 6000.0; // 20 ft or 6 m
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    length_ = AddLength(QStringLiteral("barLength"), settings.value(QLatin1String(kLengthKey), usual).toDouble(), 10.0, kLongestBar);
    blade_ = AddLength(QStringLiteral("bladeWidth"), settings.value(QLatin1String(kBladeKey), 3.0).toDouble(), 0.0, 50.0);
    trim_ = AddLength(QStringLiteral("barTrim"), settings.value(QLatin1String(kTrimKey), 0.0).toDouble(), 0.0, 1000.0);
    trim_->setToolTip(tr("Cut off at the first end of each bar, when the ends are not clean"));
    form->addRow(tr("Length of the bars:"), length_);
    form->addRow(tr("Width of the saw blade:"), blade_);
    form->addRow(tr("Cut off at the first end:"), trim_);
    layout->addLayout(form);

    buy_ = MakeTable(QStringLiteral("barsToBuy"), {tr("Section"), tr("Bar length"), tr("Bars to buy"), tr("Used")}, this);
    bars_ = MakeTable(QStringLiteral("barCuts"), {tr("Bars"), tr("Section"), tr("Pieces from each"), tr("Left over (%1)").arg(QLatin1String(document::SymbolOf(unit_))), tr("Cuts")}, this);
    layout->addWidget(buy_, 1);
    layout->addWidget(bars_, 3);
    note_ = new QLabel(this);
    note_->setObjectName(QStringLiteral("barNote"));
    note_->setWordWrap(true);
    layout->addWidget(note_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* save = buttons->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("saveBarCuts"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, &StockBarsDialog::Save);
    layout->addWidget(buttons);
    FillSections();
    stock_.length = length_->value();
    Refresh();
    buy_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    buy_->horizontalHeader()->setSectionResizeMode(SectionColumn, QHeaderView::Stretch);
    bars_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    bars_->horizontalHeader()->setStretchLastSection(true);
}

ValueBox* StockBarsDialog::AddLength(const QString& name, double value, double least, double most) {
    auto* box = new ValueBox({}, this);
    box->setObjectName(name);
    box->setDecimals(3);
    box->setRange(least, most);
    box->ShowAsLength(unit_);
    box->setKeyboardTracking(false);
    box->SetNumber(value);
    connect(box, &ValueBox::valueChanged, this, &StockBarsDialog::Refresh);
    return box;
}

QString StockBarsDialog::Shown(double mm) const {
    return QString::number(mm / document::MillimetersIn(unit_), 'f', unit_ == document::LengthUnit::Inch ? 3 : 1);
}

void StockBarsDialog::FillSections() {
    const auto own = Settings().value(QLatin1String(kOwnLengthsKey)).toMap();
    buy_->setRowCount(static_cast<int>(sections_.size()));
    for (int row = 0; row < buy_->rowCount(); ++row) {
        const auto& section = sections_[static_cast<std::size_t>(row)];
        SetCell(buy_, row, SectionColumn, QString::fromStdString(section), false);
        const double length = own.value(QString::fromStdString(section), length_->value()).toDouble();
        auto* box = AddLength(QStringLiteral("barLength%1").arg(row + 1), length, 10.0, kLongestBar);
        buy_->setCellWidget(row, LengthColumn, box);
    }
}

void StockBarsDialog::ReadStock() {
    auto settings = Settings();
    settings.setValue(QLatin1String(kLengthKey), length_->value());
    settings.setValue(QLatin1String(kBladeKey), blade_->value());
    settings.setValue(QLatin1String(kTrimKey), trim_->value());
    auto own = settings.value(QLatin1String(kOwnLengthsKey)).toMap();
    const double before = std::exchange(stock_, generators::BarStock{length_->value(), {}, blade_->value(), trim_->value()}).length;
    for (int row = 0; row < buy_->rowCount(); ++row) {
        const auto& section = sections_[static_cast<std::size_t>(row)];
        auto* box = static_cast<ValueBox*>(buy_->cellWidget(row, LengthColumn));
        if (std::abs(box->value() - before) < kSame) { // It has no length of its own.
            const QSignalBlocker quiet(box);
            box->SetNumber(stock_.length);
        }
        stock_.lengths[section] = box->value();
        if (std::abs(box->value() - stock_.length) < kSame) {
            own.remove(QString::fromStdString(section));
        } else {
            own[QString::fromStdString(section)] = box->value();
        }
    }
    settings.setValue(QLatin1String(kOwnLengthsKey), own);
}

void StockBarsDialog::Refresh() {
    ReadStock();
    plan_ = generators::NestBars(pieces_, stock_);
    ShowNumbers();
    ShowBars();
    QStringList lines;
    if (!plan_.tooLong.empty()) {
        QStringList items;
        for (const auto& piece : plan_.tooLong) {
            items << tr("item %1 (%2 %3)").arg(piece.item + 1).arg(Shown(piece.length), QLatin1String(document::SymbolOf(unit_)));
        }
        lines << tr("Longer than a bar, so not in the plan: %1.").arg(items.join(QStringLiteral(", ")));
    }
    lines << tr("The numbers on the bars are the items of the cut list. A slanted end takes its full length, and a bent part the length along its middle.");
    note_->setText(lines.join(QLatin1Char('\n')));
}

void StockBarsDialog::ShowNumbers() {
    for (int row = 0; row < buy_->rowCount(); ++row) {
        const auto& section = sections_[static_cast<std::size_t>(row)];
        double cut = 0.0;
        double bought = 0.0;
        for (const auto& bar : plan_.bars) {
            if (bar.section == section) {
                bought += bar.count * bar.length;
                for (const auto& piece : bar.pieces) {
                    cut += bar.count * piece.quantity * piece.length;
                }
            }
        }
        SetCell(buy_, row, CountColumn, QString::number(plan_.CountOf(section)));
        SetCell(buy_, row, UsedColumn, bought > 0.0 ? tr("%1 %").arg(100.0 * cut / bought, 0, 'f', 0) : QString());
    }
}

void StockBarsDialog::ShowBars() {
    double longest = 0.0;
    for (const auto& bar : plan_.bars) {
        longest = std::max(longest, bar.length);
    }
    bars_->setRowCount(0); // Also takes the pictures away
    bars_->setRowCount(static_cast<int>(plan_.bars.size()));
    for (int row = 0; row < bars_->rowCount(); ++row) {
        const auto& bar = plan_.bars[static_cast<std::size_t>(row)];
        QStringList cuts;
        for (const auto& piece : bar.pieces) {
            cuts << tr("%1 x %2").arg(piece.quantity).arg(Shown(piece.length));
        }
        SetCell(bars_, row, 0, tr("%1 x").arg(bar.count));
        SetCell(bars_, row, 1, QString::fromStdString(bar.section), false);
        SetCell(bars_, row, 2, cuts.join(QStringLiteral(" + ")), false);
        SetCell(bars_, row, 3, Shown(bar.left));
        bars_->setCellWidget(row, 4, new BarPicture(bar, longest, bars_));
    }
}

void StockBarsDialog::Save() {
    const QString path = files::SaveFileName(this, tr("Save Stock Bars"), QStringLiteral("stock-bars.csv"), tr("Table (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    if (const auto written = WritePickedText(path, QByteArray::fromStdString(document::BarPlanCsv(plan_, rows_))); !written) {
        QMessageBox::warning(this, tr("Save Stock Bars"), tr("The file could not be written: %1").arg(QString::fromStdString(written.error)));
        return;
    }
    emit Saved();
}

} // namespace spark3d::ui::desktop
