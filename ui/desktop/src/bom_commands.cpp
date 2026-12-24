// The bill of materials of the document.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "material_catalog.hpp"
#include "part_number.hpp"
#include "picked_file.hpp"
#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/project_properties.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::BomLine;
using document::BomRow;

enum Column { kItem = 0, kPartNumber = 2, kStructure = 8, kDescription = 9, kRevision = 10, kFirstOwn = 11 };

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
        return hasItem || c == kPartNumber || c == kDescription || c == kRevision || c >= kFirstOwn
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

/// Puts what the user typed in the place of what the files say.
void Overwrite(std::vector<BomLine>& lines, const document::BomSettings& settings) {
    for (auto& line : lines) {
        for (const auto& [name, value] : {std::pair(document::kPartNumberCell, &line.partNumber), std::pair(document::kDescriptionCell, &line.description),
                                          std::pair(document::kRevisionCell, &line.revision)}) {
            if (auto text = settings.Cell(line, name); !text.empty()) {
                *value = std::move(text);
            }
        }
        Overwrite(line.children, settings);
    }
}

/// A name in a file from somebody else can look like a formula, which a spreadsheet would run. An apostrophe
/// in front makes it text.
QString Quoted(QString text) {
    bool isNumber = false;
    text.toDouble(&isNumber);
    if (!isNumber && !text.isEmpty() && QStringLiteral("=+-@\t\r").contains(text.front())) {
        text.prepend(QLatin1Char('\''));
    }
    return QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
}

/// The rows as they are shown, without the levels: the item number tells them.
QByteArray AsCsv(const QTreeWidget& tree) {
    QStringList lines;
    const auto line = [&](const std::function<QString(int)>& text) {
        QStringList cells;
        for (int c = 0; c < tree.columnCount(); ++c) {
            cells << Quoted(text(c));
        }
        lines << cells.join(QLatin1Char(','));
    };
    line([&](int c) { return tree.headerItem()->text(c); });
    const std::function<void(const QTreeWidgetItem*)> add = [&](const QTreeWidgetItem* item) {
        line([&](int c) { return item->text(c); });
        for (int i = 0; i < item->childCount(); ++i) {
            add(item->child(i));
        }
    };
    for (int i = 0; i < tree.topLevelItemCount(); ++i) {
        add(tree.topLevelItem(i));
    }
    // Excel only reads UTF-8 when the file starts with this mark.
    return "\xEF\xBB\xBF" + lines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
}

} // namespace

std::vector<BomLine> DesktopWorkspace::PartLines() const {
    const auto& plain = *materials::Find("Generic");
    auto lines = document::BillOfMaterials(
        session_, activeMaterial_.name, plain.name, [&](const std::string& name, const document::ComponentPart* part) {
            if (!part) {
                return MaterialNamed(name).density;
            }
            const auto material = MaterialOf(part->properties, name); // Can be one that only the file of the part has
            return material ? material->density : plain.density;
        });
    Overwrite(lines, document::ReadBomSettings(session_));
    return lines;
}

QString DesktopWorkspace::PartNumberOf(const BomLine& line) {
    if (!line.partNumber.empty()) {
        return QString::fromStdString(line.partNumber);
    }
    return QString::fromStdString(line.file.empty() ? PartNumber(line.bodies.front()) : line.name);
}

QString DesktopWorkspace::PartNameOf(const BomLine& line) {
    const QString name = QString::fromStdString(line.name);
    return line.mirrored ? tr("%1 (opposite hand)").arg(name) : name;
}

void DesktopWorkspace::OnShowBom() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("bomDialog"));
    dialog.setWindowTitle(tr("Bill of Materials"));
    dialog.resize(1180, 440);
    auto* column = new QVBoxLayout(&dialog);
    auto* top = new QHBoxLayout;
    auto* view = new QComboBox(&dialog);
    view->setObjectName(QStringLiteral("bomView"));
    view->addItems({tr("Structured"), tr("Parts only"), tr("Model data")});
    view->setToolTip(tr("Structured shows assemblies with their parts. Parts only counts every single part. "
                        "Model data shows everything that is placed, also what the other views leave out"));
    top->addWidget(view);
    top->addStretch();
    const auto button = [&](const QString& text, const char* name, const QString& tip) {
        auto* made = new QPushButton(text, &dialog);
        made->setObjectName(QLatin1String(name));
        made->setToolTip(tip);
        made->setAutoDefault(false); // Enter ends the editing of a cell.
        top->addWidget(made);
        return made;
    };
    auto* renumber = button(tr("Renumber"), "bomRenumber", tr("Gives the rows the numbers 1, 2, 3 in the order in which they are shown"));
    auto* addColumn = button(tr("Add Column..."), "bomAddColumn", tr("Adds a column of your own, such as Supplier or Cost"));
    auto* removeColumn = button(tr("Remove Column"), "bomRemoveColumn", tr("Removes the column of the selected cell. Only your own columns can go"));
    column->addLayout(top);
    auto* tree = new QTreeWidget(&dialog);
    tree->setObjectName(QStringLiteral("bomTable"));
    tree->setAlternatingRowColors(true);
    tree->setSelectionBehavior(QAbstractItemView::SelectItems);
    tree->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    tree->setItemDelegate(new CellDelegate(tree));
    tree->header()->setSectionsClickable(true);
    tree->header()->setSortIndicatorShown(true);
    tree->header()->setSortIndicator(-1, Qt::AscendingOrder);
    column->addWidget(tree);
    auto* total = new QLabel(&dialog);
    total->setObjectName(QStringLiteral("bomTotal"));
    column->addWidget(total);

    const double volume = std::pow(document::MillimetersIn(Unit()), 3.0);
    const QStringList usual{tr("Item"), tr("Quantity"), tr("Part Number"), tr("Name"), tr("Material"),
                            tr("Volume (%1³)").arg(QLatin1String(document::SymbolOf(Unit()))), tr("Mass (kg)"), tr("Total Mass (kg)"),
                            tr("BOM Structure"), tr("Description"), tr("Revision")};
    document::BomSettings settings;
    std::vector<BomRow> rows;
    std::vector<const BomRow*> shown; // By the number that an entry of the table carries

    const auto cells = [&](const BomRow& row) {
        const auto& line = row.line;
        QStringList text{QString::fromStdString(row.item),
                         QString::number(line.count),
                         PartNumberOf(line),
                         PartNameOf(line),
                         QString::fromStdString(line.material),
                         QString::number(line.volume / volume, 'f', volume > 1.0 ? 3 : 1),
                         QString::number(line.massKg, 'f', 4),
                         QString::number(line.count * line.massKg, 'f', 4),
                         StructureNames().at(static_cast<int>(row.structure)),
                         QString::fromStdString(line.description),
                         QString::fromStdString(line.revision)};
        for (const auto& name : settings.columns) {
            text << QString::fromStdString(settings.Cell(line, name));
        }
        return text;
    };
    const std::function<void(std::vector<BomRow>&)> sort = [&](std::vector<BomRow>& level) {
        const int by = tree->header()->sortIndicatorSection();
        const bool isUp = tree->header()->sortIndicatorOrder() == Qt::AscendingOrder;
        if (by < 0 || by >= static_cast<int>(usual.size() + settings.columns.size())) {
            return;
        }
        if (by != kItem || !isUp) { // They come in the order of their items.
            std::stable_sort(level.begin(), level.end(), [&](const BomRow& a, const BomRow& b) {
                const QString first = cells(a).at(by);
                const QString second = cells(b).at(by);
                return isUp ? ComesBefore(first, second) : ComesBefore(second, first);
            });
        }
        for (auto& row : level) {
            sort(row.children);
        }
    };
    const std::function<void(QTreeWidgetItem*, const std::vector<BomRow>&)> fill = [&](QTreeWidgetItem* parent, const std::vector<BomRow>& level) {
        for (const auto& row : level) {
            auto* entry = parent ? new QTreeWidgetItem(parent, cells(row)) : new QTreeWidgetItem(tree, cells(row));
            entry->setFlags(entry->flags() | Qt::ItemIsEditable);
            entry->setData(0, Qt::UserRole, static_cast<int>(shown.size()));
            shown.push_back(&row);
            for (const int c : {1, 5, 6, 7}) {
                entry->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
            }
            fill(entry, row.children);
        }
    };
    const auto show = [&]() {
        const QSignalBlocker quiet(tree);
        settings = document::ReadBomSettings(session_);
        const auto lines = PartLines();
        rows = document::BomRows(lines, settings, static_cast<document::BomView>(view->currentIndex()));
        sort(rows);
        shown.clear();
        tree->clear();
        QStringList names = usual;
        for (const auto& name : settings.columns) {
            names << QString::fromStdString(name);
        }
        tree->setColumnCount(static_cast<int>(names.size()));
        tree->setHeaderLabels(names);
        fill(nullptr, rows);
        tree->expandAll();
        for (int c = 0; c < tree->columnCount(); ++c) {
            tree->resizeColumnToContents(c);
        }
        renumber->setEnabled(view->currentIndex() != static_cast<int>(document::BomView::Model));
        removeColumn->setEnabled(false);
        total->setText(tr("Total mass: %1 kg")
                           .arg(document::TotalMassKg(document::BomRows(lines, settings, document::BomView::Structured)), 0, 'f', 4));
    };
    const auto store = [&](const document::BomSettings& changed) {
        Report(document::StoreBomSettings(session_, changed), tr("Changed the bill of materials."));
        show();
    };
    connect(view, &QComboBox::currentIndexChanged, &dialog, show);
    connect(tree->header(), &QHeaderView::sortIndicatorChanged, &dialog, show);
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, &dialog,
            [&](const QModelIndex& now) { removeColumn->setEnabled(now.column() >= usual.size()); });
    connect(tree, &QTreeWidget::itemChanged, &dialog, [&](QTreeWidgetItem* entry, int c) {
        const BomRow& row = *shown.at(entry->data(0, Qt::UserRole).toUInt());
        const std::string text = entry->text(c).trimmed().toStdString();
        auto changed = settings;
        switch (c) {
        case kItem: {
            // On the second level only the last part of "2.1" is its own.
            const auto prefix = row.item.substr(0, row.item.find_last_of('.') + 1);
            const std::string number = text.starts_with(prefix) ? text.substr(prefix.size()) : text;
            if (number.find('.') != std::string::npos) {
                Refuse(tr("An item number has no dots of its own. Type the last part only."));
                break; // The table shows the old number again.
            }
            const auto parent = entry->parent();
            const int count = parent ? parent->childCount() : tree->topLevelItemCount();
            for (int i = 0; i < count; ++i) { // The row that had the number takes a free one.
                const auto* other = parent ? parent->child(i) : tree->topLevelItem(i);
                const auto& path = shown.at(other->data(0, Qt::UserRole).toUInt())->path;
                if (const auto had = changed.items.find(path); had != changed.items.end() && had->second == number) {
                    changed.items.erase(had);
                }
            }
            if (number.empty()) {
                changed.items.erase(row.path);
            } else {
                changed.items[row.path] = number;
            }
            break;
        }
        case kPartNumber: changed.SetCell(row.line, document::kPartNumberCell, text); break;
        case kStructure:
            changed.SetStructure(row.line, static_cast<document::BomStructure>(std::max<qsizetype>(0, StructureNames().indexOf(entry->text(c)))));
            break;
        case kDescription: changed.SetCell(row.line, document::kDescriptionCell, text); break;
        case kRevision: changed.SetCell(row.line, document::kRevisionCell, text); break;
        default:
            if (c >= usual.size()) {
                changed.SetCell(row.line, settings.columns.at(static_cast<std::size_t>(c - usual.size())), text);
            }
        }
        // The table is made anew, and the editor of this cell must be gone by then.
        QMetaObject::invokeMethod(&dialog, [&store, changed]() { store(changed); }, Qt::QueuedConnection);
    });
    connect(renumber, &QPushButton::clicked, &dialog, [&]() {
        auto changed = settings;
        document::NumberInOrder(changed, rows);
        store(changed);
    });
    connect(addColumn, &QPushButton::clicked, &dialog, [&]() {
        QStringList offered;
        for (const auto& field : document::kPropertyFields) {
            const auto known = QString::fromLatin1(field.name);
            if (!usual.contains(known) && std::find(settings.columns.begin(), settings.columns.end(), field.name) == settings.columns.end()) {
                offered << known;
            }
        }
        // An empty line first, for a name of one's own
        const QString name = QInputDialog::getItem(&dialog, tr("Add Column"), tr("Choose a property of the parts, or type a name"),
                                                   QStringList{QString()} + offered, 0, true).trimmed();
        if (name.isEmpty()) {
            return;
        }
        const auto& own = settings.columns;
        if (name.startsWith(QLatin1Char('#')) || usual.contains(name) || std::find(own.begin(), own.end(), name.toStdString()) != own.end()) {
            Refuse(tr("There is a column %1 already.").arg(name));
            return;
        }
        auto changed = settings;
        changed.columns.push_back(name.toStdString());
        store(changed);
    });
    connect(removeColumn, &QPushButton::clicked, &dialog, [&]() {
        const auto index = tree->currentColumn() - usual.size();
        if (index < 0) {
            return;
        }
        auto changed = settings;
        const std::string name = changed.columns.at(static_cast<std::size_t>(index));
        changed.columns.erase(changed.columns.begin() + index);
        std::erase_if(changed.parts, [&](auto& part) {
            part.second.cells.erase(name);
            return part.second == document::BomPart{};
        });
        store(changed);
    });
    show();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    auto* save = buttons->addButton(tr("Export CSV..."), QDialogButtonBox::ActionRole);
    save->setAutoDefault(false);
    save->setObjectName(QStringLiteral("bomExport"));
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        const QString file = files::SaveFileName(&dialog, tr("Export Bill of Materials"),
                                                 documentName_ + QStringLiteral(" parts.csv"), tr("CSV Files (*.csv)"));
        if (file.isEmpty()) {
            return;
        }
        QSaveFile out(file);
        // A tablet lets the app write to the picked file only, not beside it.
        out.setDirectWriteFallback(!kCoreCanOpenPickedFiles);
        const QByteArray text = AsCsv(*tree);
        if (out.open(QIODevice::WriteOnly) && out.write(text) == text.size() && out.commit()) {
            emit StatusMessage(tr("Exported %1").arg(file));
        } else {
            Refuse(tr("%1 was not written. %2").arg(file, out.errorString()));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    column->addWidget(buttons);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
