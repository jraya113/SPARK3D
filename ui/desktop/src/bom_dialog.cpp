#include "bom_dialog.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "spark3d/document/bom_totals.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"
#include "tree_csv.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::BomRow;

enum Column { kItem = 0,
              kPartNumber = 2,
              kMass = 6,
              kStructure = 8,
              kDescription = 9,
              kRevision = 10,
              kFirstOwn = 11 };

/// In the order of BomStructure.
QStringList StructureNames() {
    return {QCoreApplication::translate("BillOfMaterials", "Normal"), QCoreApplication::translate("BillOfMaterials", "Phantom"),
            QCoreApplication::translate("BillOfMaterials", "Reference"), QCoreApplication::translate("BillOfMaterials", "Purchased"),
            QCoreApplication::translate("BillOfMaterials", "Inseparable")};
}

/// Lets the user type only where the table can be changed, and pick the structure from a list.
class CellDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int c = index.column();
        if (c == kStructure) {
            auto* choice = new QComboBox(parent);
            choice->addItems(StructureNames());
            connect(choice, &QComboBox::activated, this, [this, choice]() {
                auto* self = const_cast<CellDelegate*>(this);
                emit self->commitData(choice);
                emit self->closeEditor(choice);
            });
            return choice;
        }
        const bool hasItem = c == kItem && !index.data().toString().isEmpty();
        return hasItem || c == kPartNumber || c == kMass || c == kDescription || c == kRevision || c >= kFirstOwn
                   ? QStyledItemDelegate::createEditor(parent, option, index)
                   : nullptr;
    }
    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        if (auto* choice = qobject_cast<QComboBox*>(editor)) {
            choice->setCurrentText(index.data().toString());
        } else {
            QStyledItemDelegate::setEditorData(editor, index);
        }
    }
    void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override {
        const auto* choice = qobject_cast<QComboBox*>(editor);
        const auto* text = qobject_cast<QLineEdit*>(editor);
        const QString now = choice ? choice->currentText() : text ? text->text() : QString();
        if (now != index.data().toString()) { // Looking into a cell changes nothing.
            model->setData(index, now);
        }
    }
};

bool ComesBefore(const QString& a, const QString& b) {
    bool isNumber = false;
    bool isOther = false;
    const double first = a.toDouble(&isNumber);
    const double second = b.toDouble(&isOther);
    return isNumber && isOther ? first < second : QString::localeAwareCompare(a, b) < 0;
}

/// Takes over what the same rows say now, in the order in which they are shown. False when there are others.
bool TakeOver(std::vector<BomRow>& rows, std::vector<BomRow>& now) {
    if (rows.size() != now.size()) {
        return false;
    }
    for (auto& row : rows) {
        const auto same = std::find_if(now.begin(), now.end(), [&](const BomRow& other) { return other.path == row.path; });
        if (same == now.end() || !TakeOver(row.children, same->children)) {
            return false;
        }
        row.item = same->item;
        row.line = same->line;
        row.structure = same->structure;
    }
    return true;
}

} // namespace

BomDialog::BomDialog(BomDialogHost host, QWidget* parent) : QDialog(parent), host_(std::move(host)) {
    setObjectName(QStringLiteral("bomDialog"));
    setWindowTitle(tr("Bill of Materials"));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    usual_ = {tr("Item"), tr("Quantity"), tr("Part Number"), tr("Name"), tr("Material"),
              tr("Volume (%1³)").arg(QLatin1String(document::SymbolOf(host_.unit))), tr("Mass (kg)"), tr("Total Mass (kg)"),
              tr("BOM Structure"), tr("Description"), tr("Revision")};
    new QVBoxLayout(this);
    MakeTop();
    MakeTable();
    Show();
    MakeButtons();
    const QSize most = screen()->availableSize() * 9 / 10;
    resize(std::min(std::max(1180, tree_->header()->length() + 60), most.width()), std::min(560, most.height()));
}

QPushButton* BomDialog::MakeButton(QHBoxLayout& row, const QString& text, const char* name, const QString& tip) {
    auto* made = new QPushButton(text, this);
    made->setObjectName(QLatin1String(name));
    made->setToolTip(tip);
    made->setAutoDefault(false); // Enter ends the editing of a cell.
    row.addWidget(made);
    return made;
}

void BomDialog::MakeTop() {
    auto* top = new QHBoxLayout;
    view_ = new QComboBox(this);
    view_->setObjectName(QStringLiteral("bomView"));
    view_->addItems({tr("Structured"), tr("Parts only"), tr("Model data")});
    view_->setToolTip(tr("Structured shows assemblies with their parts. Parts only counts every single part. "
                         "Model data shows everything that is placed, also what the other views leave out"));
    top->addWidget(view_);
    top->addStretch();
    renumber_ = MakeButton(*top, tr("Renumber"), "bomRenumber", tr("Gives the rows the numbers 1, 2, 3 in the order in which they are shown"));
    auto* addColumn = MakeButton(*top, tr("Add Column..."), "bomAddColumn", tr("Adds a column of your own, such as Supplier or Cost"));
    removeColumn_ = MakeButton(*top, tr("Remove Column"), "bomRemoveColumn",
                               tr("Removes the column of the selected cell. Only your own columns can go"));
    static_cast<QVBoxLayout*>(layout())->addLayout(top);
    connect(view_, &QComboBox::currentIndexChanged, this, &BomDialog::Show);
    connect(renumber_, &QPushButton::clicked, this, &BomDialog::Renumber);
    connect(addColumn, &QPushButton::clicked, this, &BomDialog::AddColumn);
    connect(removeColumn_, &QPushButton::clicked, this, &BomDialog::RemoveColumn);
}

void BomDialog::MakeTable() {
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("bomTable"));
    tree_->setAlternatingRowColors(true);
    tree_->setSelectionBehavior(QAbstractItemView::SelectItems);
    tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                           QAbstractItemView::SelectedClicked | QAbstractItemView::AnyKeyPressed);
    tree_->setItemDelegate(new CellDelegate(tree_));
    tree_->header()->setSectionsClickable(true);
    tree_->header()->setSortIndicatorShown(true);
    tree_->header()->setSortIndicator(-1, Qt::AscendingOrder);
    layout()->addWidget(tree_);
    total_ = new QLabel(this);
    total_->setObjectName(QStringLiteral("bomTotal"));
    layout()->addWidget(total_);
    connect(tree_->header(), &QHeaderView::sortIndicatorChanged, this, &BomDialog::Show);
    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& now) { removeColumn_->setEnabled(IsOwnColumn(now.column())); });
    connect(tree_, &QTreeWidget::itemChanged, this, &BomDialog::OnCellTyped);
}

void BomDialog::MakeButtons() {
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    auto* save = buttons->addButton(tr("Export CSV..."), QDialogButtonBox::ActionRole);
    save->setAutoDefault(false);
    save->setObjectName(QStringLiteral("bomExport"));
    connect(save, &QPushButton::clicked, this, &BomDialog::Export);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout()->addWidget(buttons);
}

QStringList BomDialog::CellsOf(const BomRow& row) const {
    const auto& line = row.line;
    const double volume = std::pow(document::MillimetersIn(host_.unit), 3.0);
    QStringList text{QString::fromStdString(row.item),
                     QString::number(line.count),
                     sheets::PartNumberOf(line),
                     sheets::PartNameOf(line),
                     QString::fromStdString(line.material),
                     QString::number(line.volume / volume, 'f', volume > 1.0 ? 3 : 1),
                     QString::number(line.massKg, 'f', 4),
                     QString::number(line.count * line.massKg, 'f', 4),
                     StructureNames().at(static_cast<int>(row.structure)),
                     QString::fromStdString(line.description),
                     QString::fromStdString(line.revision)};
    for (const auto& name : settings_.columns) {
        text << QString::fromStdString(settings_.Cell(line, name));
    }
    if (const auto* cost = document::CostColumn(settings_)) {
        text << QString::fromStdString(document::TextOf(document::Times(document::CostOfOne(row, settings_, *cost).sum, line.count)));
    }
    return text;
}

const BomRow& BomDialog::RowOf(const QTreeWidgetItem& entry) const {
    return *shown_.at(entry.data(0, Qt::UserRole).toUInt());
}

void BomDialog::Sort(std::vector<BomRow>& level) const {
    const int by = tree_->header()->sortIndicatorSection();
    const bool isUp = tree_->header()->sortIndicatorOrder() == Qt::AscendingOrder;
    if (by < 0 || by >= static_cast<int>(Headings().size())) {
        return;
    }
    if (by != kItem || !isUp) { // They come in the order of their items.
        std::stable_sort(level.begin(), level.end(), [&](const BomRow& a, const BomRow& b) {
            const QString first = CellsOf(a).at(by);
            const QString second = CellsOf(b).at(by);
            return isUp ? ComesBefore(first, second) : ComesBefore(second, first);
        });
    }
    for (auto& row : level) {
        Sort(row.children);
    }
}

void BomDialog::Fill(QTreeWidgetItem* parent, const std::vector<BomRow>& level) {
    for (const auto& row : level) {
        auto* entry = parent ? new QTreeWidgetItem(parent, CellsOf(row)) : new QTreeWidgetItem(tree_, CellsOf(row));
        entry->setFlags(entry->flags() | Qt::ItemIsEditable);
        entry->setData(0, Qt::UserRole, static_cast<int>(shown_.size()));
        shown_.push_back(&row);
        for (const int c : {1, 5, 6, 7}) {
            entry->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
        }
        Fill(entry, row.children);
    }
}

bool BomDialog::IsOwnColumn(int column) const {
    return column >= usual_.size() && column < usual_.size() + static_cast<qsizetype>(settings_.columns.size());
}

QStringList BomDialog::Headings() const {
    QStringList names = usual_;
    for (const auto& name : settings_.columns) {
        names << QString::fromStdString(name);
    }
    if (document::CostColumn(settings_)) {
        names << tr("Total Cost");
    }
    return names;
}

std::vector<BomRow> BomDialog::ReadRows() {
    settings_ = document::ReadBomSettings(host_.session);
    lines_ = host_.lines();
    return document::BomRows(lines_, settings_, static_cast<document::BomView>(view_->currentIndex()));
}

void BomDialog::Show() {
    const QSignalBlocker quiet(tree_);
    const auto* current = tree_->currentItem();
    const std::string path = current ? RowOf(*current).path : std::string();
    const int column = tree_->currentColumn();
    rows_ = ReadRows();
    Sort(rows_);
    shown_.clear();
    tree_->clear();
    const QStringList names = Headings();
    tree_->setColumnCount(static_cast<int>(names.size()));
    tree_->setHeaderLabels(names);
    Fill(nullptr, rows_);
    tree_->expandAll();
    for (int c = 0; c < tree_->columnCount(); ++c) {
        tree_->resizeColumnToContents(c);
    }
    renumber_->setEnabled(view_->currentIndex() != static_cast<int>(document::BomView::Model));
    removeColumn_->setEnabled(false);
    ShowTotals();
    SelectCell(path, column);
}

void BomDialog::ShowTotals() {
    const auto all = document::BomRows(lines_, settings_, document::BomView::Structured);
    QString text = tr("Total mass: %1 kg").arg(document::TotalMassKg(all), 0, 'f', 4);
    if (const auto* column = document::CostColumn(settings_)) {
        const auto cost = document::TotalCost(all, settings_, *column);
        text += QStringLiteral("     ") + tr("Total cost: %1").arg(cost.sum.empty() ? tr("none yet") : QString::fromStdString(TextOf(cost.sum)));
        if (cost.without > 0 && !cost.sum.empty()) {
            text += QStringLiteral(" ") + tr("(lines without a cost: %1)").arg(cost.without);
        }
    }
    total_->setText(text);
}

bool BomDialog::Refresh() {
    const QSignalBlocker quiet(tree_);
    auto now = ReadRows();
    if (Headings().size() != tree_->columnCount() || !TakeOver(rows_, now)) {
        return false;
    }
    for (QTreeWidgetItemIterator entry(tree_); *entry; ++entry) {
        const QStringList text = CellsOf(RowOf(**entry));
        for (int c = 0; c < text.size(); ++c) {
            if ((*entry)->text(c) != text.at(c)) {
                (*entry)->setText(c, text.at(c));
            }
        }
    }
    ShowTotals();
    return true;
}

void BomDialog::SelectCell(const std::string& path, int column) {
    for (QTreeWidgetItemIterator entry(tree_); *entry && !path.empty(); ++entry) {
        if (RowOf(**entry).path == path) {
            tree_->setCurrentItem(*entry, column);
            return;
        }
    }
}

void BomDialog::Store(const document::BomSettings& changed) {
    host_.report(document::StoreBomSettings(host_.session, changed), tr("Changed the bill of materials."));
}

void BomDialog::ChangeItemNumber(document::BomSettings& changed, const QTreeWidgetItem& entry, const std::string& text) {
    const BomRow& row = RowOf(entry);
    // On the second level only the last part of "2.1" is its own.
    const auto prefix = row.item.substr(0, row.item.find_last_of('.') + 1);
    const std::string number = text.starts_with(prefix) ? text.substr(prefix.size()) : text;
    if (number.find('.') != std::string::npos) {
        host_.refuse(tr("An item number has no dots of its own. Type the last part only."));
        return; // The table shows the old number again.
    }
    const auto* parent = entry.parent();
    const int count = parent ? parent->childCount() : tree_->topLevelItemCount();
    for (int i = 0; i < count; ++i) { // The row that had the number takes a free one.
        const auto& path = RowOf(parent ? *parent->child(i) : *tree_->topLevelItem(i)).path;
        if (const auto had = changed.items.find(path); had != changed.items.end() && had->second == number) {
            changed.items.erase(had);
        }
    }
    if (number.empty()) {
        changed.items.erase(row.path);
    } else {
        changed.items[row.path] = number;
    }
}

void BomDialog::ChangeMass(document::BomSettings& changed, const document::BomLine& line, const std::string& text) {
    const auto mass = document::MassKgIn(text);
    if (!text.empty() && !mass) {
        host_.refuse(tr("Type a mass such as 0.85 kg, 850 g, 1.9 lb or 30 oz."));
        return; // The table shows the old mass again.
    }
    changed.SetCell(line, document::kMassCell, mass ? QString::number(*mass, 'g', 12).toStdString() : std::string());
}

void BomDialog::OnCellTyped(QTreeWidgetItem* entry, int column) {
    const BomRow& row = RowOf(*entry);
    const std::string text = entry->text(column).trimmed().toStdString();
    auto changed = settings_;
    switch (column) {
    case kItem: ChangeItemNumber(changed, *entry, text); break;
    case kPartNumber: changed.SetCell(row.line, document::kPartNumberCell, text); break;
    case kStructure:
        changed.SetStructure(row.line, static_cast<document::BomStructure>(std::max<qsizetype>(0, StructureNames().indexOf(entry->text(column)))));
        break;
    case kDescription: changed.SetCell(row.line, document::kDescriptionCell, text); break;
    case kRevision: changed.SetCell(row.line, document::kRevisionCell, text); break;
    case kMass: ChangeMass(changed, row.line, text); break;
    default:
        if (IsOwnColumn(column)) {
            changed.SetCell(row.line, settings_.columns.at(static_cast<std::size_t>(column - usual_.size())), text);
        }
    }
    if (changed != settings_) {
        Store(changed);
    }
    if (column == kItem || !Refresh()) {
        // The table is made anew, and the editor of this cell must be gone by then.
        QMetaObject::invokeMethod(this, &BomDialog::Show, Qt::QueuedConnection);
    }
}

void BomDialog::Renumber() {
    auto changed = settings_;
    document::NumberInOrder(changed, rows_);
    Store(changed);
    Show();
}

void BomDialog::AddColumn() {
    const auto& own = settings_.columns;
    QStringList offered;
    for (const auto& field : document::kPropertyFields) {
        const auto known = QString::fromLatin1(field.name);
        if (!usual_.contains(known) && std::find(own.begin(), own.end(), field.name) == own.end()) {
            offered << known;
        }
    }
    // An empty line first, for a name of one's own
    const QString name = QInputDialog::getItem(this, tr("Add Column"), tr("Choose a property of the parts, or type a name"),
                                               QStringList{QString()} + offered, 0, true).trimmed();
    if (name.isEmpty()) {
        return;
    }
    if (name.startsWith(QLatin1Char('#')) || usual_.contains(name) || std::find(own.begin(), own.end(), name.toStdString()) != own.end()) {
        host_.refuse(tr("There is a column %1 already.").arg(name));
        return;
    }
    auto changed = settings_;
    changed.columns.push_back(name.toStdString());
    Store(changed);
    Show();
}

void BomDialog::RemoveColumn() {
    const auto index = tree_->currentColumn() - usual_.size();
    if (!IsOwnColumn(tree_->currentColumn())) {
        return;
    }
    auto changed = settings_;
    const std::string name = changed.columns.at(static_cast<std::size_t>(index));
    changed.columns.erase(changed.columns.begin() + index);
    std::erase_if(changed.parts, [&](auto& part) {
        part.second.cells.erase(name);
        return part.second == document::BomPart{};
    });
    Store(changed);
    Show();
}

void BomDialog::Export() {
    const QString name = host_.documentName + QStringLiteral(" parts.csv");
    const QString file = files::SaveFileName(this, tr("Export Bill of Materials"),
                                             host_.folder.isEmpty() ? name : QDir(host_.folder).filePath(name), tr("CSV Files (*.csv)"));
    if (file.isEmpty()) {
        return;
    }
    if (const auto written = WritePickedText(file, AsCsv(*tree_)); written) {
        host_.tell(tr("Exported %1").arg(ShownFile(file)));
    } else {
        host_.refuse(tr("%1 was not written. %2").arg(ShownFile(file), QString::fromStdString(written.error)));
    }
}

} // namespace spark3d::ui::desktop
