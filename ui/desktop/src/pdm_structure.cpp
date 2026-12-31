// The parts list, Where Used and Part Versions of the Spark Vault tab.
#include "pdm_structure.hpp"

#include "pdm_compare.hpp"
#include "pdm_export.hpp"
#include "spark3d/generators/library.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

enum Column { kName, kQuantity, kVersion, kLatest, kRevision, kState, kFolder, kColumns };
constexpr int kItemRole = Qt::UserRole + 1;
constexpr int kNewest = 0; // Among the choices for a version, which are version numbers otherwise
constexpr int kNewestReleased = -1;

QString Q(const std::string& text) { return QString::fromStdString(text); }

int ChoiceOf(const Link& link) {
    switch (link.follow) {
    case Follow::Latest: return kNewest;
    case Follow::Released: return kNewestReleased;
    case Follow::Version: return link.version;
    }
    return kNewest;
}

} // namespace

QString QuantityText(std::int64_t quantity) {
    if (quantity == kNotCounted) {
        return QStringLiteral("?");
    }
    return QString::number(quantity);
}

QString FollowText(const Link& link) {
    if (link.isFixed) {
        return QObject::tr("Fixed by the release");
    }
    switch (link.follow) {
    case Follow::Latest: return QObject::tr("Newest");
    case Follow::Released: return QObject::tr("Newest released");
    case Follow::Version: return QObject::tr("Always version %1").arg(link.version);
    }
    return {};
}

QString StandardPartName(const std::string& key) {
    const auto part = generators::ReadLibraryKey(key);
    return Q(part ? generators::LibraryPartName(*part) : key);
}

// ---------------------------------------------------------------------------------------------
// Parts List and Where Used

PdmStructureDialog::PdmStructureDialog(PdmSession& session, const FileInfo& file, Kind kind, bool mayStore, QWidget* parent)
    : PdmDialog("pdmStructureDialog", (kind == Kind::Parts ? tr("Parts List of %1") : tr("Where %1 Is Used")).arg(Q(file.name)), {}, parent),
      session_(session), kind_(kind), name_(Q(file.name)) {
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("pdmStructureTabs"));
    levels_ = AddList("pdmStructureLevels", tr("Levels"), true);
    list_ = AddList("pdmStructureList", kind == Kind::Parts ? tr("Totals") : tr("All Assemblies"), false);
    connect(levels_, &QTreeWidget::itemExpanded, this, &PdmStructureDialog::Open);
    if (kind == Kind::Parts) {
        auto* compare = new PdmCompareList(session, file.id, mayStore, tabs_);
        tabs_->addTab(compare, tr("Compare Versions"));
        connect(tabs_, &QTabWidget::currentChanged, this, [this, compare]() {
            const bool isComparing = tabs_->currentWidget() == compare;
            export_->setVisible(!isComparing); // It has a button of its own.
            state_->setVisible(!isComparing);
            if (isComparing) {
                compare->Start();
            }
        });
    }
    form_->addRow(tabs_);
    auto* row = new QHBoxLayout;
    export_ = new QPushButton(tr("Export..."), this);
    export_->setObjectName(QStringLiteral("pdmStructureExport"));
    export_->setAutoDefault(false);
    export_->setEnabled(false);
    connect(export_, &QPushButton::clicked, this, &PdmStructureDialog::Export);
    row->addWidget(export_);
    row->addStretch();
    form_->addRow(row);
    state_ = new QLabel(tr("Reading the vault..."), this);
    state_->setObjectName(QStringLiteral("pdmStructureState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    form_->addRow(state_);
    Finish();
    resize(860, 520);
    Load(file.id, mayStore);
}

QTreeWidget* PdmStructureDialog::AddList(const char* name, const QString& title, bool levels) {
    auto* tree = new QTreeWidget(tabs_);
    tree->setObjectName(QString::fromLatin1(name));
    const QString quantity = kind_ == Kind::Parts ? (levels ? tr("Quantity") : tr("Total")) : (levels ? tr("Holds") : tr("Holds in all"));
    tree->setHeaderLabels({tr("Name"), quantity, tr("Version"), tr("Latest version"), tr("Revision"), tr("State"), tr("Folder")});
    tree->setRootIsDecorated(levels);
    tree->setUniformRowHeights(true);
    tree->setMinimumHeight(300);
    tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    tree->setColumnWidth(kName, 280);
    tabs_->addTab(tree, title);
    return tree;
}

void PdmStructureDialog::Load(Id file, bool mayStore) {
    const QPointer<PdmStructureDialog> self(this);
    session_.Run<Structure>(
        {},
        [file, mayStore, kind = kind_](PdmSession::Access& access) {
            return kind == Kind::Parts ? access.files->PartsList(file, 0, mayStore) : access.client->WhereUsed(file);
        },
        [self](const Structure& structure) {
            if (self) {
                self->Show(structure);
            }
        },
        [self](const PdmSession::Problem& problem) {
            if (self) {
                self->state_->setText(QString::fromUtf8(problem.what()));
                self->state_->setStyleSheet(QStringLiteral("color: %1").arg(CurrentTheme().error.name()));
            }
        });
}

void PdmStructureDialog::Show(const Structure& structure) {
    structure_ = structure;
    below_.assign(structure_.items.size(), {});
    for (std::size_t i = 0; i < structure_.links.size(); ++i) {
        const auto& link = structure_.links[i];
        below_[static_cast<std::size_t>(kind_ == Kind::Parts ? link.parent : link.part)].push_back(static_cast<int>(i));
    }
    if (structure_.items.empty()) {
        return;
    }
    auto* top = LineFor(0, 1);
    levels_->addTopLevelItem(top);
    top->setExpanded(true);
    ShowList();
    const bool isEmpty = structure_.links.empty();
    export_->setEnabled(!isEmpty);
    if (kind_ == Kind::WhereUsed) {
        QString text = isEmpty ? tr("Nothing in the vault uses %1.").arg(name_) : tr("Bold assemblies are not part of any other.");
        if (std::ranges::any_of(structure_.links, [](const auto& link) { return link.quantity == kNotCounted; })) {
            text += QLatin1Char(' ') + tr("A question mark stands where nobody has counted the parts yet. This happens when someone who may change files opens the "
                                          "Parts List of that assembly.");
        }
        state_->setText(text);
    } else if (!structure_.notCounted.empty()) {
        state_->setText(tr("A question mark stands where nobody has counted the parts yet. This happens when someone who may change files opens this list."));
    } else {
        state_->setText(isEmpty ? tr("%1 has no parts.").arg(name_) : tr("Open a line to see what is inside. Totals counts each part over all levels."));
    }
}

void PdmStructureDialog::ShowList() {
    QList<QTreeWidgetItem*> lines;
    for (std::size_t i = 1; i < structure_.items.size(); ++i) {
        auto* line = LineFor(static_cast<int>(i), structure_.items[i].total);
        line->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
        lines.append(line);
    }
    std::ranges::stable_sort(lines, [](const QTreeWidgetItem* a, const QTreeWidgetItem* b) {
        return QString::localeAwareCompare(a->text(kName), b->text(kName)) < 0;
    });
    list_->addTopLevelItems(lines);
    ShowWholeColumns();
}

QTreeWidgetItem* PdmStructureDialog::LineFor(int item, std::int64_t quantity) const {
    const auto& shown = structure_.items[static_cast<std::size_t>(item)];
    auto* line = new QTreeWidgetItem;
    line->setData(kName, kItemRole, item);
    line->setText(kQuantity, QuantityText(quantity));
    if (shown.file == 0) {
        line->setText(kName, StandardPartName(shown.path));
        line->setText(kState, tr("Standard part"));
    } else {
        const QString path = Q(shown.path);
        line->setText(kName, path.section(QLatin1Char('/'), -1));
        line->setText(kVersion, QString::number(shown.version));
        line->setText(kLatest, QString::number(shown.latest));
        line->setText(kRevision, Q(shown.revision));
        line->setText(kState, Q(NameOf(shown.state)));
        line->setText(kFolder, path.section(QLatin1Char('/'), 0, -2));
    }
    if (kind_ == Kind::WhereUsed && item != 0 && below_[static_cast<std::size_t>(item)].empty()) {
        QFont bold = list_->font();
        bold.setBold(true);
        line->setFont(kName, bold);
    }
    line->setChildIndicatorPolicy(below_[static_cast<std::size_t>(item)].empty() ? QTreeWidgetItem::DontShowIndicator : QTreeWidgetItem::ShowIndicator);
    return line;
}

void PdmStructureDialog::Open(QTreeWidgetItem* line) {
    if (line->childCount() > 0) {
        return;
    }
    QList<QTreeWidgetItem*> lines;
    for (const int i : below_[static_cast<std::size_t>(line->data(kName, kItemRole).toInt())]) {
        const auto& link = structure_.links[static_cast<std::size_t>(i)];
        lines.append(LineFor(kind_ == Kind::Parts ? link.part : link.parent, link.quantity));
    }
    line->addChildren(lines);
    ShowWholeColumns();
}

void PdmStructureDialog::ShowWholeColumns() {
    for (auto* tree : {levels_, list_}) {
        for (int column = kQuantity; column < kFolder; ++column) {
            const int now = tree->columnWidth(column);
            tree->resizeColumnToContents(column);
            tree->setColumnWidth(column, std::max(now, tree->columnWidth(column)));
        }
    }
}

void PdmStructureDialog::Export() {
    if (const QString said = SaveTable(*this, windowTitle(), RowsOf(*list_), {kQuantity, kVersion, kLatest}); !said.isEmpty()) {
        state_->setText(said);
    }
}

// ---------------------------------------------------------------------------------------------
// Part Versions

PdmPartVersionsDialog::PdmPartVersionsDialog(const FileDetails& assembly, QWidget* parent)
    : PdmDialog("pdmPartVersionsDialog", tr("Part Versions of %1").arg(Q(assembly.file.name)), tr("Apply"), parent), parts_(assembly.uses) {
    auto* text = new QLabel(tr("Choose the version of each part that the assembly takes while it is in work. A release fixes the versions of that moment."), this);
    text->setWordWrap(true);
    form_->addRow(text);
    auto* table = new QTableWidget(static_cast<int>(parts_.size()), 4, this);
    table->setObjectName(QStringLiteral("pdmPartVersions"));
    table->setHorizontalHeaderLabels({tr("Part"), tr("Used now"), tr("Latest version"), tr("Takes")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setMinimumHeight(260);
    for (int i = 0; i < table->rowCount(); ++i) {
        const auto& part = parts_[static_cast<std::size_t>(i)];
        table->setItem(i, 0, new QTableWidgetItem(Q(part.path)));
        table->item(i, 0)->setToolTip(Q(part.path));
        table->setItem(i, 1, new QTableWidgetItem(QString::number(part.version)));
        table->setItem(i, 2, new QTableWidgetItem(QString::number(part.latest)));
        auto* choice = new QComboBox(table);
        choice->addItem(tr("Newest"), kNewest);
        choice->addItem(tr("Newest released"), kNewestReleased);
        for (int version = part.latest; version > 0; --version) {
            choice->addItem(tr("Always version %1").arg(version), version);
        }
        choice->setCurrentIndex(choice->findData(ChoiceOf(part)));
        table->setCellWidget(i, 3, choice);
        choices_.push_back(choice);
    }
    table->resizeColumnsToContents();
    table->resizeRowsToContents();
    form_->addRow(table);
    Finish();
    resize(700, sizeHint().height());
}

std::vector<PdmPartVersionsDialog::Change> PdmPartVersionsDialog::Changes() const {
    std::vector<Change> changes;
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        const int choice = choices_[i]->currentData().toInt();
        if (choice == ChoiceOf(parts_[i])) {
            continue;
        }
        Change change{parts_[i].file};
        if (choice == kNewestReleased) {
            change.follow = Follow::Released;
        } else if (choice != kNewest) {
            change.follow = Follow::Version;
            change.version = choice;
        }
        changes.push_back(change);
    }
    return changes;
}

} // namespace spark3d::ui::desktop
