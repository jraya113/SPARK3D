#include "assistant_folders.hpp"

#include "assistant_paths.hpp"
#include "file_dialogs.hpp"

#include <QCheckBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include <memory>

namespace spark3d::ui::desktop {

namespace {

constexpr int kListHeight = 70;

} // namespace

AssistantFolders::AssistantFolders(QWidget* parent) : QWidget(parent) {
    const auto rules = FileRules::Saved();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* intro = new QLabel(tr("AI programs can save files beside the open document, or in Documents when it has no file yet. They can also use these folders and the folders inside:"), this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* row = new QHBoxLayout;
    folders_ = new QListWidget(this);
    folders_->setObjectName(QStringLiteral("assistantFolders"));
    folders_->setFixedHeight(kListHeight);
    for (const auto& folder : rules.folders) {
        folders_->addItem(QDir::toNativeSeparators(folder));
    }
    row->addWidget(folders_, 1);
    auto* buttons = new QVBoxLayout;
    auto* add = new QPushButton(tr("Add..."), this);
    add->setObjectName(QStringLiteral("assistantAddFolder"));
    add->setAutoDefault(false);
    auto* remove = new QPushButton(tr("Remove"), this);
    remove->setObjectName(QStringLiteral("assistantRemoveFolder"));
    remove->setAutoDefault(false);
    remove->setEnabled(false);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    row->addLayout(buttons);
    layout->addLayout(row);

    mayReplace_ = new QCheckBox(tr("May replace files that they did not make"), this);
    mayReplace_->setObjectName(QStringLiteral("assistantReplace"));
    mayReplace_->setToolTip(tr("Spark Designer cannot bring a replaced file back."));
    mayReplace_->setChecked(rules.mayReplace);
    layout->addWidget(mayReplace_);

    connect(add, &QPushButton::clicked, this, [this]() {
        const QString folder = QDir::toNativeSeparators(files::ExistingDirectory(this, tr("Folder for AI Programs")));
        if (!folder.isEmpty() && folders_->findItems(folder, Qt::MatchExactly).isEmpty()) {
            folders_->addItem(folder);
            Save();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        const std::unique_ptr<QListWidgetItem> taken(folders_->takeItem(folders_->currentRow())); // The list gives it away.
        Save();
    });
    connect(folders_, &QListWidget::currentRowChanged, remove, [remove](int current) { remove->setEnabled(current >= 0); });
    connect(mayReplace_, &QCheckBox::toggled, this, [this]() { Save(); });
}

void AssistantFolders::Save() const {
    FileRules rules;
    for (int i = 0; i < folders_->count(); ++i) {
        rules.folders << QDir::fromNativeSeparators(folders_->item(i)->text());
    }
    rules.mayReplace = mayReplace_->isChecked();
    rules.Save();
}

} // namespace spark3d::ui::desktop
