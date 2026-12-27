#include "pdm_list_dialog.hpp"

#include "theme.hpp"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>

#include <set>

namespace spark3d::ui::desktop {

namespace {

constexpr int kIdRole = Qt::UserRole + 1;

} // namespace

PdmListDialog::PdmListDialog(const char* name, const QString& title, PdmSession& session, QWidget* parent)
    : PdmDialog(name, title, {}, parent), session_(session) {}

QTableWidget* PdmListDialog::AddTable(const char* name, const QStringList& columns) {
    auto* table = new QTableWidget(0, static_cast<int>(columns.size()), this);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(columns);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(table, &QTableWidget::itemSelectionChanged, this, &PdmListDialog::UpdateButtons);
    tables_.push_back(table);
    return table;
}

void PdmListDialog::AddLine(QTableWidget& table, const QStringList& cells, Id id) {
    const int row = table.rowCount();
    table.insertRow(row);
    for (int column = 0; column < cells.size(); ++column) {
        auto* cell = new QTableWidgetItem(cells[column]);
        cell->setData(kIdRole, QVariant::fromValue<qlonglong>(id));
        table.setItem(row, column, cell);
    }
}

void PdmListDialog::FitColumns(QTableWidget& table) {
    for (int column = 0; column < table.columnCount(); ++column) {
        if (table.horizontalHeader()->sectionResizeMode(column) != QHeaderView::Stretch) {
            table.resizeColumnToContents(column);
        }
    }
}

std::vector<PdmListDialog::Id> PdmListDialog::Chosen(const QTableWidget& table) {
    std::set<Id> ids;
    for (const auto* item : table.selectedItems()) {
        ids.insert(item->data(kIdRole).toLongLong());
    }
    return {ids.begin(), ids.end()};
}

void PdmListDialog::AddButton(QHBoxLayout& row, const char* name, const QString& text, std::function<bool()> can, std::function<void()> run) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(QString::fromLatin1(name));
    button->setAutoDefault(false);
    connect(button, &QPushButton::clicked, this, std::move(run));
    row.addWidget(button);
    buttons_.push_back({button, std::move(can)});
}

void PdmListDialog::AddState(const char* name) {
    state_ = new QLabel(this);
    state_->setObjectName(QString::fromLatin1(name));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    form_->addRow(state_);
}

void PdmListDialog::UpdateButtons() {
    for (const auto& [button, can] : buttons_) {
        button->setEnabled(!isBusy_ && can());
    }
}

void PdmListDialog::SetBusy(bool busy) {
    isBusy_ = busy;
    for (auto* table : tables_) {
        table->setEnabled(!busy);
    }
    UpdateButtons();
    if (busy) {
        Say(tr("Reading the vault..."), false);
    }
}

void PdmListDialog::Say(const QString& text, bool problem) {
    state_->setText(text);
    state_->setStyleSheet(problem ? QStringLiteral("color: %1").arg(CurrentTheme().error.name()) : QString());
}

} // namespace spark3d::ui::desktop
