#include "recovery_window.hpp"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

RecoveryWindow::RecoveryWindow(QList<RecoveredDocument> left, Answers answers, QWidget* parent)
    : QDialog(parent), left_(std::move(left)), gone_(static_cast<std::size_t>(left_.size()), false), answers_(std::move(answers)) {
    setObjectName(QStringLiteral("recoveryDialog"));
    setWindowTitle(tr("Recover Documents"));
    resize(680, 380);
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Spark Designer closed before these changes were saved. Restore opens the last automatic copy. "
                               "Your own file stays as it is until you save."),
                            this);
    text->setWordWrap(true);
    layout->addWidget(text);
    BuildTable();
    layout->addWidget(table_);
    BuildButtons();
}

void RecoveryWindow::BuildTable() {
    table_ = new QTableWidget(static_cast<int>(left_.size()), 3, this);
    table_->setObjectName(QStringLiteral("recoveryTable"));
    table_->setHorizontalHeaderLabels({tr("Document"), tr("Copied"), tr("Saved as")});
    table_->verticalHeader()->hide();
    table_->setIconSize({96, 72});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setStretchLastSection(true);
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto& each = left_[row];
        auto* name = new QTableWidgetItem(each.name);
        if (const QPixmap picture(each.picture); !picture.isNull()) {
            name->setIcon(picture);
        }
        table_->setItem(row, 0, name);
        table_->setItem(row, 1, new QTableWidgetItem(QLocale().toString(each.time, QLocale::ShortFormat)));
        table_->setItem(row, 2, new QTableWidgetItem(each.original.file.isEmpty() ? tr("Never saved") : ShownFile(each.original.file)));
    }
    table_->resizeColumnsToContents();
    table_->resizeRowsToContents();
    table_->selectRow(0);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this]() { Use(answers_.restore); });
}

void RecoveryWindow::BuildButtons() {
    auto* buttons = new QDialogButtonBox(this);
    const auto add = [&](const QString& label, QDialogButtonBox::ButtonRole role, const char* name) {
        auto* button = buttons->addButton(label, role);
        button->setObjectName(QLatin1String(name));
        return button;
    };
    auto* restore = add(tr("Restore"), QDialogButtonBox::ActionRole, "recoveryRestore");
    auto* saveAs = add(tr("Save As..."), QDialogButtonBox::ActionRole, "recoverySaveAs");
    auto* discard = add(tr("Discard"), QDialogButtonBox::DestructiveRole, "recoveryDiscard");
    add(tr("Later"), QDialogButtonBox::RejectRole, "recoveryLater");
    restore->setDefault(true);
    layout()->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(restore, &QPushButton::clicked, this, [this]() { Use(answers_.restore); });
    connect(saveAs, &QPushButton::clicked, this, [this]() { Use(answers_.saveAs); });
    connect(discard, &QPushButton::clicked, this, [this]() { Discard(); });
}

QList<RecoveredDocument> RecoveryWindow::Waiting() const {
    QList<RecoveredDocument> out;
    for (qsizetype i = 0; i < left_.size(); ++i) {
        if (!gone_[static_cast<std::size_t>(i)]) {
            out << left_[i];
        }
    }
    return out;
}

void RecoveryWindow::Use(const std::function<bool(const RecoveredDocument&)>& answer) {
    const int row = table_->currentRow();
    if (row < 0 || gone_[static_cast<std::size_t>(row)] || !answer(left_[row])) {
        return;
    }
    gone_[static_cast<std::size_t>(row)] = true;
    table_->hideRow(row);
    const auto next = std::find(gone_.begin(), gone_.end(), false);
    if (next == gone_.end()) {
        accept();
    } else {
        table_->selectRow(static_cast<int>(next - gone_.begin()));
    }
}

void RecoveryWindow::Discard() {
    Use([this](const RecoveredDocument& left) {
        if (QMessageBox::question(this, windowTitle(), tr("Discard the unsaved changes to %1? This cannot be undone.").arg(left.name)) !=
            QMessageBox::Yes) {
            return false;
        }
        answers_.discard(left);
        return true;
    });
}

} // namespace spark3d::ui::desktop
