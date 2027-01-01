#include "part_parameter_page.hpp"

#include "parameter_units.hpp"
#include "theme.hpp"

#include <QHeaderView>
#include <QLineEdit>
#include <QSignalBlocker>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

enum Column { kName, kFormula, kValue, kPart };

QTableWidgetItem* Fixed(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

} // namespace

PartParameterPage::PartParameterPage(const document::ICommandSession& session, document::ComponentLibrary& library, const QLineEdit& search, Set set, QWidget* parent)
    : QTableWidget(0, 4, parent), session_(session), library_(library), set_(std::move(set)) {
    setObjectName(QStringLiteral("partParameterTable"));
    setHorizontalHeaderLabels({tr("Name"), tr("Formula"), tr("Value"), tr("Part")});
    horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    horizontalHeader()->setSectionResizeMode(kValue, QHeaderView::ResizeToContents);
    horizontalHeaderItem(kFormula)->setToolTip(tr("A formula with names of other parts or of the assembly stays in the assembly. The part gets its number"));
    verticalHeader()->hide();
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    connect(&search, &QLineEdit::textChanged, this, &PartParameterPage::Sift);
    connect(this, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) { Take(*item); });
    Fill();
}

void PartParameterPage::Fill() {
    const QSignalBlocker quiet(this);
    auto all = document::PlacedParameters(session_, library_);
    if (!all) {
        setToolTip(QString::fromStdString(all.error));
        return; // The rows stay, so that the wrong formula can be corrected.
    }
    setToolTip({});
    shown_ = std::move(all.value);
    const ParameterUnits units(session_);
    setRowCount(static_cast<int>(shown_.size()));
    for (int row = 0; row < rowCount(); ++row) {
        const auto& p = shown_[static_cast<std::size_t>(row)];
        const bool isDriven = !p.driver.empty();
        const bool isReached = document::IsReached(p);
        auto* formula = new QTableWidgetItem(units.Shown(isDriven ? p.driver : p.own.expression, p.own.kind));
        if (!p.whyFixed.empty()) {
            formula->setFlags(formula->flags() & ~Qt::ItemIsEditable);
            formula->setToolTip(QString::fromStdString(p.whyFixed));
        } else if (isDriven) {
            QFont bold = font();
            bold.setBold(true);
            formula->setFont(bold);
            formula->setToolTip(tr("The assembly keeps this formula. Type a number to end it"));
        }
        if (!isReached) {
            formula->setForeground(CurrentTheme().error);
            formula->setToolTip(tr("The part does not have the size that this formula gives, %1").arg(units.ValueText(p.value, p.own.kind)));
        }
        setItem(row, kName, Fixed(QString::fromStdString(p.name)));
        setItem(row, kFormula, formula);
        setItem(row, kValue, Fixed(units.ValueText(isDriven && isReached ? p.value : p.own.value, p.own.kind)));
        setItem(row, kPart, Fixed(QString::fromStdString(p.partName)));
    }
    Sift(wanted_);
}

void PartParameterPage::Sift(const QString& wanted) {
    wanted_ = wanted.trimmed();
    for (int row = 0; row < rowCount(); ++row) {
        setRowHidden(row, !item(row, kName)->text().contains(wanted_, Qt::CaseInsensitive) && !item(row, kFormula)->text().contains(wanted_, Qt::CaseInsensitive));
    }
}

void PartParameterPage::Take(const QTableWidgetItem& item) {
    if (item.column() != kFormula) {
        return;
    }
    const auto& p = shown_[static_cast<std::size_t>(item.row())];
    const ParameterUnits units(session_);
    const std::string formula = units.FormulaFor(item.text(), p.own.kind, {p.own.expression, p.driver});
    // The table must not be filled again while it still handles an item.
    QMetaObject::invokeMethod(
        this,
        [this, name = p.name, formula]() {
            set_(name, formula);
            Fill();
        },
        Qt::QueuedConnection);
}

} // namespace spark3d::ui::desktop
