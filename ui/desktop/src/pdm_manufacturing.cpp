// The manufacturing list of the Spark Vault tab.
#include "pdm_manufacturing.hpp"

#include "pdm_export.hpp"
#include "pdm_items.hpp"
#include "pdm_structure.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <memory>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

enum Column { kName, kDescription, kQuantity, kUnit, kSource, kSupplier, kSupplierNumber, kCost, kSum, kCurrency, kNumber, kVersion, kColumns };
constexpr int kLinkRole = Qt::UserRole + 1; // Under Levels: a place among the links, or -1 for the assembly itself
constexpr int kItemRole = Qt::UserRole + 2; // Under Totals: a place among the totals
constexpr int kMostRows = 50'000;           // Of an exported list with all levels
using LinkKind = ManufacturingLink::Kind;

QString Q(const std::string& text) { return QString::fromStdString(text); }

bool IsKnown(double quantity) { return quantity != static_cast<double>(kNotCounted); }

QString Shown(double quantity) { return IsKnown(quantity) ? ShownNumber(quantity) : QStringLiteral("?"); }

QString NameOf(const ManufacturingItem& item) {
    if (item.isStandard || item.name.starts_with("library:")) {
        return StandardPartName(item.name);
    }
    const QString description = Q(item.item.description);
    if (description.isEmpty() || item.file != 0) {
        return Q(item.name);
    }
    return description;
}

/// The row of a file for a spreadsheet, where numbers have a point
QStringList RowOf(const QTreeWidgetItem& line) {
    QStringList cells;
    for (int column = 0; column < kColumns; ++column) {
        QString text = line.text(column);
        if (column == kQuantity || column == kCost || column == kSum) {
            if (const auto number = TypedNumber(text)) {
                text = QString::number(*number, 'g', 12);
            }
        }
        cells << text;
    }
    return cells;
}

/// Where a line is, for finding it again after the list was read again
QString WayTo(const QTreeWidgetItem* line) {
    QString way;
    for (; line != nullptr; line = line->parent()) {
        way += line->text(kName) + QLatin1Char('\n');
    }
    return way;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// A part for the list

PdmListPartDialog::PdmListPartDialog(const QString& assembly, const std::vector<Item>& known, const QString& part, double quantity, QWidget* parent)
    : PdmDialog("pdmListPartDialog", part.isEmpty() ? tr("Add Part") : tr("Change Quantity"), part.isEmpty() ? tr("Add") : tr("Change"), parent) {
    auto* about = new QLabel(part.isEmpty() ? tr("What the workshop also needs for one %1. The design stays as it is.").arg(assembly)
                                            : tr("How many of %1 the workshop needs for one %2. The design stays as it is.").arg(part, assembly), this);
    about->setWordWrap(true);
    form_->addRow(about);
    if (part.isEmpty()) {
        number_ = new QComboBox(this);
        number_->setObjectName(QStringLiteral("pdmListPartNumber"));
        number_->setEditable(true);
        for (const auto& item : known) {
            number_->addItem(item.description.empty() ? Q(item.number) : QStringLiteral("%1 (%2)").arg(Q(item.number), Q(item.description)), Q(item.number));
        }
        number_->setCurrentIndex(-1);
        number_->completer()->setFilterMode(Qt::MatchContains);
        number_->completer()->setCompletionMode(QCompleter::PopupCompletion);
        number_->setToolTip(tr("Choose one of the items, or type a part number"));
        form_->addRow(tr("Part number"), number_);
    }
    quantity_ = new QLineEdit(quantity > 0.0 ? ShownNumber(quantity) : QStringLiteral("1"), this);
    quantity_->setObjectName(QStringLiteral("pdmListPartQuantity"));
    form_->addRow(tr("Quantity"), quantity_);
    Finish();
}

std::string PdmListPartDialog::Number() const {
    const QString text = number_->currentText().trimmed();
    const int chosen = number_->findText(text);
    return (chosen >= 0 ? number_->itemData(chosen).toString() : text).toStdString();
}

double PdmListPartDialog::Quantity() const {
    return TypedNumber(quantity_->text()).value_or(0.0);
}

QString PdmListPartDialog::Problem() const {
    if (number_ != nullptr && number_->currentText().trimmed().isEmpty()) {
        return tr("Choose an item, or type a part number.");
    }
    const double quantity = Quantity();
    return quantity > 0.0 && quantity <= kLargestQuantity ? QString() : tr("The quantity has to be a number above 0.");
}

// ---------------------------------------------------------------------------------------------
// The list

PdmManufacturingDialog::PdmManufacturingDialog(PdmSession& session, const FileInfo& assembly, bool mayEdit, QWidget* parent)
    : PdmListDialog("pdmManufacturingDialog", tr("Manufacturing List of %1").arg(Q(assembly.name)), session, parent), assembly_(assembly), mayEdit_(mayEdit) {
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("pdmManufacturingTabs"));
    levels_ = AddTree("pdmManufacturingLevels", tr("Levels"));
    totals_ = AddTree("pdmManufacturingTotals", tr("Totals"));
    totals_->setRootIsDecorated(false);
    totals_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(levels_, &QTreeWidget::itemExpanded, this, &PdmManufacturingDialog::Open);
    connect(tabs_, &QTabWidget::currentChanged, this, &PdmManufacturingDialog::UpdateButtons);
    form_->addRow(tabs_);
    costs_ = new QLabel(this);
    costs_->setObjectName(QStringLiteral("pdmManufacturingCosts"));
    costs_->setTextFormat(Qt::PlainText);
    costs_->setWordWrap(true);
    form_->addRow(costs_);
    AddButtons();
    AddState("pdmManufacturingState");
    Finish();
    resize(1100, 620);
    Read({}, {});
}

QTreeWidget* PdmManufacturingDialog::AddTree(const char* name, const QString& title) {
    auto* tree = new QTreeWidget(tabs_);
    tree->setObjectName(QString::fromLatin1(name));
    tree->setHeaderLabels({tr("Name"), tr("Description"), tr("Quantity"), tr("Unit"), tr("Source"), tr("Supplier"), tr("Supplier's number"), tr("Cost of one"), tr("Cost"), tr("Currency"),
                           tr("Part number"), tr("Version")});
    tree->setUniformRowHeights(true);
    tree->setMinimumHeight(300);
    tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    connect(tree, &QTreeWidget::itemSelectionChanged, this, &PdmManufacturingDialog::UpdateButtons);
    tabs_->addTab(tree, title);
    return tree;
}

void PdmManufacturingDialog::AddButtons() {
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmManufacturingEdit", tr("Edit Item..."), [this]() { return mayEdit_ && !ChosenItems().empty(); }, [this]() { EditItems(); });
    AddButton(*row, "pdmManufacturingAdd", tr("Add Part..."), [this]() { return mayEdit_ && Target() >= 0; }, [this]() { AddPart(); });
    AddButton(*row, "pdmManufacturingQuantity", tr("Quantity..."), [this]() { return CanChange(); }, [this]() { SetQuantity(); });
    AddButton(*row, "pdmManufacturingLeaveOut", tr("Leave Out"), [this]() { return CanChange() && Selected()->kind != LinkKind::LeftOut; }, [this]() {
        const auto place = *Selected();
        const bool isAdded = place.kind == LinkKind::Added; // Nothing of it is in the design.
        Change(place.parent, At(place.item).item.number, isAdded ? std::nullopt : std::optional(ListChange::Kind::LeaveOut), 0.0);
    });
    AddButton(*row, "pdmManufacturingReset", tr("As in the Design"),
              [this]() { return CanChange() && Selected()->kind != LinkKind::AsDesigned && Selected()->kind != LinkKind::Added; }, [this]() {
        const auto place = *Selected();
        Change(place.parent, At(place.item).item.number, std::nullopt, 0.0);
    });
    AddButton(*row, "pdmManufacturingExport", tr("Export..."), [this]() { return contents_.list.items.size() > 1; }, [this]() { Export(); });
    row->addStretch();
    form_->addRow(row);
}

void PdmManufacturingDialog::Read(std::function<void(PdmSession::Access&)> first, const QString& done) {
    Load<Contents>(
        [first = std::move(first), file = assembly_.id, mayEdit = mayEdit_](PdmSession::Access& access) {
            if (first) {
                first(access);
            }
            const auto design = access.files->PartsList(file, 0, mayEdit);
            Contents contents{Manufacture(design, access.client->Items(NumbersIn(design))), {}, access.client->Items({}).items};
            contents.totals = TotalsOf(contents.list);
            return contents;
        },
        [this](const Contents& contents) { Show(contents); }, done);
}

void PdmManufacturingDialog::Show(const Contents& contents) {
    QSet<QString> open;
    for (QTreeWidgetItemIterator line(levels_); *line != nullptr; ++line) {
        if ((*line)->isExpanded()) {
            open.insert(WayTo(*line));
        }
    }
    contents_ = contents;
    below_.assign(contents_.list.items.size(), {});
    for (std::size_t i = 0; i < contents_.list.links.size(); ++i) {
        below_[static_cast<std::size_t>(contents_.list.links[i].parent)].push_back(static_cast<int>(i));
    }
    levels_->clear();
    totals_->clear();
    auto* top = LineFor(-1);
    levels_->addTopLevelItem(top);
    top->setExpanded(true);
    OpenAgain(top, open);
    for (std::size_t i = 0; i < contents_.totals.size(); ++i) {
        const auto& item = contents_.totals[i];
        auto* line = LineFor(item, item.total, item.total);
        line->setData(kName, kItemRole, static_cast<int>(i));
        totals_->addTopLevelItem(line);
    }
    FitTrees();
    ShowCosts();
}

void PdmManufacturingDialog::ShowCosts() {
    const auto& list = contents_.list;
    QStringList sums;
    for (const auto& [currency, sum] : list.costs) {
        sums << (QLocale().toString(sum, 'f', 2) + QLatin1Char(' ') + Q(currency)).trimmed();
    }
    QString text = sums.isEmpty() ? tr("No costs are known yet. Select a line and click Edit Item to enter one.") : tr("Cost of one %1: %2.").arg(Q(assembly_.name), sums.join(QStringLiteral(" + ")));
    if (list.withoutCost > 0 && !sums.isEmpty()) {
        text += QLatin1Char(' ') + (list.withoutCost == 1 ? tr("The cost of 1 bought part is missing.") : tr("The costs of %1 bought parts are missing.").arg(list.withoutCost));
    }
    if (!list.isCounted) {
        text += QLatin1Char(' ') + tr("Lines with a question mark are not counted yet, and their cost is not in the sum.");
    }
    costs_->setText(text);
}

QTreeWidgetItem* PdmManufacturingDialog::LineFor(const ManufacturingItem& item, double quantity, double total) const {
    auto* line = new QTreeWidgetItem;
    line->setText(kName, NameOf(item));
    line->setText(kDescription, item.file == 0 && !item.isStandard ? QString() : Q(item.item.description));
    line->setText(kQuantity, Shown(quantity));
    line->setText(kUnit, Q(item.item.unit));
    line->setText(kSource, SourceText(item.item.source));
    line->setText(kSupplier, Q(item.item.supplier));
    line->setText(kSupplierNumber, Q(item.item.supplierNumber));
    if (const auto cost = CostOf(item.item.cost)) {
        line->setText(kCost, ShownNumber(*cost));
        line->setText(kSum, IsKnown(total) ? ShownNumber(*cost * total) : QStringLiteral("?"));
        line->setText(kCurrency, Q(item.item.currency));
    }
    line->setText(kNumber, item.isStandard ? QString() : Q(item.item.number));
    line->setText(kVersion, item.file == 0 ? QString() : tr("%1 (%2)").arg(item.version).arg(Q(services::pdm::NameOf(item.state))));
    return line;
}

QTreeWidgetItem* PdmManufacturingDialog::LineFor(int link) const {
    const auto* shown = link < 0 ? nullptr : &contents_.list.links[static_cast<std::size_t>(link)];
    const int item = shown ? shown->part : 0;
    const double quantity = shown ? shown->quantity : 1.0;
    auto* line = LineFor(At(item), quantity, quantity);
    line->setData(kName, kLinkRole, link);
    if (shown && shown->kind != LinkKind::AsDesigned) {
        const bool isOut = shown->kind == LinkKind::LeftOut;
        QFont font = levels_->font();
        font.setBold(!isOut);
        font.setStrikeOut(isOut);
        line->setFont(kName, font);
        line->setFont(kQuantity, font);
        line->setToolTip(kName, isOut ? tr("Left out here, although the design has it") : shown->kind == LinkKind::Added ? tr("Added here. The design does not have it") : tr("The design has another quantity"));
    }
    const bool isOpen = !below_[static_cast<std::size_t>(item)].empty() && !(shown && shown->kind == LinkKind::LeftOut);
    line->setChildIndicatorPolicy(isOpen ? QTreeWidgetItem::ShowIndicator : QTreeWidgetItem::DontShowIndicator);
    return line;
}

void PdmManufacturingDialog::Open(QTreeWidgetItem* line) {
    const int link = line->data(kName, kLinkRole).toInt();
    if (line->childCount() > 0 || line->childIndicatorPolicy() == QTreeWidgetItem::DontShowIndicator) {
        return;
    }
    const int item = link < 0 ? 0 : contents_.list.links[static_cast<std::size_t>(link)].part;
    QList<QTreeWidgetItem*> lines;
    for (const int one : below_[static_cast<std::size_t>(item)]) {
        lines.append(LineFor(one));
    }
    line->addChildren(lines);
    FitTrees();
}

void PdmManufacturingDialog::OpenAgain(QTreeWidgetItem* line, const QSet<QString>& open) {
    for (int i = 0; i < line->childCount(); ++i) {
        if (open.contains(WayTo(line->child(i)))) {
            line->child(i)->setExpanded(true);
            OpenAgain(line->child(i), open);
        }
    }
}

void PdmManufacturingDialog::FitTrees() {
    for (auto* tree : {levels_, totals_}) {
        for (int column = 0; column < kColumns; ++column) {
            tree->resizeColumnToContents(column);
        }
        tree->setColumnWidth(kName, std::min(tree->columnWidth(kName) + 12, 380));
        tree->setColumnWidth(kDescription, std::min(tree->columnWidth(kDescription), 260));
    }
}

std::optional<PdmManufacturingDialog::Place> PdmManufacturingDialog::Selected() const {
    const auto lines = levels_->selectedItems();
    if (tabs_->currentWidget() != levels_ || lines.isEmpty()) {
        return std::nullopt;
    }
    const int link = lines.front()->data(kName, kLinkRole).toInt();
    if (link < 0) {
        return Place{};
    }
    const auto& chosen = contents_.list.links[static_cast<std::size_t>(link)];
    return Place{chosen.part, chosen.parent, chosen.kind, chosen.quantity};
}

std::vector<Item> PdmManufacturingDialog::ChosenItems() const {
    std::vector<Item> items;
    const auto add = [&items](const ManufacturingItem& item) {
        if (!item.item.number.empty()) {
            items.push_back(item.item);
        }
    };
    if (const auto place = Selected()) {
        add(At(place->item));
    } else if (tabs_->currentWidget() == totals_) {
        for (const auto* line : totals_->selectedItems()) {
            add(contents_.totals[static_cast<std::size_t>(line->data(kName, kItemRole).toInt())]);
        }
    }
    return items;
}

bool PdmManufacturingDialog::CanChange() const {
    const auto place = Selected();
    return mayEdit_ && place && place->parent >= 0 && !At(place->parent).item.number.empty() && !At(place->item).item.number.empty();
}

int PdmManufacturingDialog::Target() const {
    const auto place = Selected();
    if (!place) {
        return -1;
    }
    const bool isAssembly = place->parent < 0 || !below_[static_cast<std::size_t>(place->item)].empty();
    const int target = isAssembly ? place->item : place->parent;
    return At(target).item.number.empty() ? -1 : target;
}

void PdmManufacturingDialog::EditItems() {
    const auto items = ChosenItems();
    PdmItemDialog dialog(items, false, this);
    dialog.SuggestCurrency(UsualCurrency(contents_.known));
    if (dialog.exec() == QDialog::Accepted) {
        Read([changed = dialog.Items()](PdmSession::Access& access) { access.client->StoreItems(changed); }, tr("Saved."));
    }
}

void PdmManufacturingDialog::AddPart() {
    const int target = Target();
    PdmListPartDialog dialog(NameOf(At(target)), contents_.known, {}, 1.0, this);
    if (dialog.exec() == QDialog::Accepted) {
        Change(target, dialog.Number(), ListChange::Kind::Add, dialog.Quantity());
    }
}

void PdmManufacturingDialog::SetQuantity() {
    const auto place = *Selected();
    PdmListPartDialog dialog(NameOf(At(place.parent)), {}, NameOf(At(place.item)), place.quantity, this);
    if (dialog.exec() == QDialog::Accepted) {
        Change(place.parent, At(place.item).item.number, place.kind == LinkKind::Added ? ListChange::Kind::Add : ListChange::Kind::Quantity, dialog.Quantity());
    }
}

void PdmManufacturingDialog::Change(int parent, const std::string& part, std::optional<ListChange::Kind> kind, double quantity) {
    Read(
        [assembly = At(parent).item.number, part, kind, quantity](PdmSession::Access& access) {
            std::vector<ListChange> changes; // Read again, because someone else can have changed the list meanwhile
            for (auto& change : access.client->Items({assembly}).changes) {
                if (IsSameNumber(change.parent, assembly) && !IsSameNumber(change.part, part)) {
                    changes.push_back(std::move(change));
                }
            }
            if (kind) {
                changes.push_back({assembly, part, *kind, quantity});
            }
            access.client->ChangeList(assembly, changes);
        },
        tr("Saved."));
}

QList<QStringList> PdmManufacturingDialog::LevelRows() const {
    QStringList head = RowOf(*levels_->headerItem());
    head.prepend(tr("Level"));
    QList<QStringList> rows{head};
    const std::function<void(int, int)> add = [&](int link, int level) {
        const auto& links = contents_.list.links;
        if (rows.size() > kMostRows || (link >= 0 && links[static_cast<std::size_t>(link)].kind == LinkKind::LeftOut)) {
            return;
        }
        const std::unique_ptr<QTreeWidgetItem> line(LineFor(link));
        QStringList row = RowOf(*line);
        row.prepend(QString::number(level));
        rows << row;
        for (const int below : below_[static_cast<std::size_t>(link < 0 ? 0 : links[static_cast<std::size_t>(link)].part)]) {
            add(below, level + 1);
        }
    };
    add(-1, 0);
    return rows;
}

void PdmManufacturingDialog::Export() {
    const bool isTotals = tabs_->currentWidget() == totals_;
    QList<QStringList> rows;
    if (isTotals) {
        rows << RowOf(*totals_->headerItem());
        for (int i = 0; i < totals_->topLevelItemCount(); ++i) {
            rows << RowOf(*totals_->topLevelItem(i));
        }
    } else {
        rows = LevelRows();
        if (rows.size() > kMostRows) {
            Say(tr("This list is too long with all its levels. Export the totals instead."), true);
            return;
        }
    }
    const int shift = isTotals ? 0 : 1; // The level comes first.
    std::set<int> numbers{kQuantity + shift, kCost + shift, kSum + shift};
    if (!isTotals) {
        numbers.insert(0);
    }
    if (const QString said = SaveTable(*this, windowTitle(), rows, numbers); !said.isEmpty()) {
        Say(said, false);
    }
}

} // namespace spark3d::ui::desktop
