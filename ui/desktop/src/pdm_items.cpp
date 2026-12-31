// Items of the Spark Vault tab: what the company knows about each part number.
#include "pdm_items.hpp"

#include "pdm_export.hpp"
#include "pdm_structure.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QTableWidget>

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

enum Column { kNumber, kDescription, kSource, kSupplier, kSupplierNumber, kCost, kCurrency, kUnit, kNotes };
constexpr int kKeep = -1; // Among the sources, for several items

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString ShownCost(const std::string& cost) {
    const auto number = CostOf(cost);
    return number ? ShownNumber(*number) : Q(cost);
}

/// Whether all have the same in this field
bool IsSame(const std::vector<Item>& items, std::string Item::*field) {
    return std::ranges::all_of(items, [&](const Item& item) { return item.*field == items.front().*field; });
}

} // namespace

QString ShownNumber(double number) {
    QLocale locale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    return locale.toString(number, 'g', 12);
}

std::optional<double> TypedNumber(const QString& text) {
    QString plain = text.trimmed();
    if (!plain.contains(QLatin1Char('.'))) {
        plain.replace(QLatin1Char(','), QLatin1Char('.')); // Two of them are no number.
    }
    return CostOf(plain.toStdString());
}

QString SourceText(Source source) {
    return source == Source::Bought ? QObject::tr("Bought") : QObject::tr("Made");
}

std::string UsualCurrency(const std::vector<Item>& items) {
    std::map<std::string, int> counts;
    for (const auto& item : items) {
        if (!item.currency.empty()) {
            ++counts[item.currency];
        }
    }
    const auto most = std::ranges::max_element(counts, {}, [](const auto& one) { return one.second; });
    return most == counts.end() ? std::string() : most->first;
}

// ---------------------------------------------------------------------------------------------
// One item, or several

PdmItemDialog::PdmItemDialog(const std::vector<Item>& items, bool isNumbered, QWidget* parent)
    : PdmDialog("pdmItemDialog", items.empty() ? tr("New Item") : tr("Edit Items"), tr("Save"), parent), items_(items), isNumbered_(isNumbered) {
    if (items.empty()) {
        number_ = new QLineEdit(this);
        number_->setObjectName(QStringLiteral("pdmItemNumber"));
        number_->setMaxLength(100);
        if (isNumbered) {
            number_->setPlaceholderText(tr("Leave empty for the next number of the vault"));
        }
        form_->addRow(tr("Part number"), number_);
    } else {
        const auto& first = items.front().number;
        auto* about = new QLabel(items.size() == 1 ? (first.starts_with("library:") ? StandardPartName(first) : Q(first))
                                                   : tr("%1 items. What you leave empty stays as it is.").arg(items.size()), this);
        about->setObjectName(QStringLiteral("pdmItemAbout"));
        about->setWordWrap(true);
        form_->addRow(tr("Part number"), about);
    }
    static_cast<void>(AddText("pdmItemDescription", tr("Description"), &Item::description));
    source_ = new QComboBox(this);
    source_->setObjectName(QStringLiteral("pdmItemSource"));
    if (items.size() > 1) {
        source_->addItem(tr("As it is"), kKeep);
    }
    source_->addItem(tr("Made"), static_cast<int>(Source::Made));
    source_->addItem(tr("Bought, with everything in it"), static_cast<int>(Source::Bought));
    if (items.size() == 1) {
        source_->setCurrentIndex(source_->findData(static_cast<int>(items.front().source)));
    }
    form_->addRow(tr("Source"), source_);
    static_cast<void>(AddText("pdmItemSupplier", tr("Supplier"), &Item::supplier));
    static_cast<void>(AddText("pdmItemSupplierNumber", tr("Supplier's number"), &Item::supplierNumber));
    cost_ = AddText("pdmItemCost", tr("Cost of one"), &Item::cost);
    if (!cost_->text().isEmpty()) {
        cost_->setText(ShownCost(cost_->text().toStdString()));
    }
    cost_->setToolTip(tr("For an assembly that you make, only what is added to the cost of its parts, such as the work"));
    currency_ = AddText("pdmItemCurrency", tr("Currency"), &Item::currency);
    currency_->setPlaceholderText(tr("For example USD or EUR"));
    AddText("pdmItemUnit", tr("Unit"), &Item::unit)->setPlaceholderText(tr("Pieces, or for example kg or ml"));
    static_cast<void>(AddText("pdmItemNotes", tr("Notes"), &Item::notes));
    Finish();
    resize(480, sizeHint().height());
}

QLineEdit* PdmItemDialog::AddText(const char* name, const QString& label, std::string Item::*field) {
    auto* edit = new QLineEdit(this);
    edit->setObjectName(QString::fromLatin1(name));
    edit->setMaxLength(static_cast<int>(kLongestItemText));
    if (!items_.empty() && IsSame(items_, field)) {
        edit->setText(Q(items_.front().*field));
    } else if (!items_.empty()) {
        edit->setPlaceholderText(tr("Different"));
    }
    form_->addRow(label, edit);
    fields_.push_back({field, edit});
    return edit;
}

QString PdmItemDialog::Problem() const {
    if (number_ != nullptr && !isNumbered_ && number_->text().trimmed().isEmpty()) {
        return tr("Type a part number.");
    }
    if (!cost_->text().trimmed().isEmpty() && !TypedNumber(cost_->text())) {
        return tr("The cost has to be a number, without the currency.");
    }
    return {};
}

void PdmItemDialog::SuggestCurrency(const std::string& currency) {
    if (items_.size() <= 1 && currency_->text().isEmpty()) {
        currency_->setText(Q(currency));
    }
}

bool PdmItemDialog::WantsNumber() const {
    return number_ != nullptr && number_->text().trimmed().isEmpty();
}

std::vector<Item> PdmItemDialog::Items() const {
    auto items = items_;
    if (items.empty()) {
        items.push_back({number_->text().trimmed().toStdString()});
    }
    const int source = source_->currentData().toInt();
    for (auto& item : items) {
        for (const auto& [field, edit] : fields_) {
            const QString text = edit->text().trimmed();
            if (items.size() > 1 && text.isEmpty()) {
                continue;
            }
            const auto number = edit == cost_ ? TypedNumber(text) : std::nullopt;
            item.*field = number ? QString::number(*number, 'g', 12).toStdString() : text.toStdString();
        }
        if (source != kKeep) {
            item.source = static_cast<Source>(source);
        }
    }
    return items;
}

// ---------------------------------------------------------------------------------------------
// All items

PdmItemsDialog::PdmItemsDialog(PdmSession& session, bool mayEdit, QWidget* parent)
    : PdmListDialog("pdmItemsDialog", tr("Items"), session, parent), mayEdit_(mayEdit) {
    auto* about = new QLabel(tr("An item says who sells a part number, what it costs, and whether you make or buy it. Things without a file, such as glue or paint, "
                                "can be items too."), this);
    about->setWordWrap(true);
    form_->addRow(about);
    words_ = new QLineEdit(this);
    words_->setObjectName(QStringLiteral("pdmItemsWords"));
    words_->setPlaceholderText(tr("Search in the list"));
    words_->setClearButtonEnabled(true);
    connect(words_, &QLineEdit::textChanged, this, &PdmItemsDialog::Filter);
    form_->addRow(words_);
    table_ = AddTable("pdmItems", {tr("Part number"), tr("Description"), tr("Source"), tr("Supplier"), tr("Supplier's number"), tr("Cost"), tr("Currency"), tr("Unit"), tr("Notes")});
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setWordWrap(false);
    table_->setMinimumHeight(300);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this]() {
        if (mayEdit_) {
            Edit(false);
        }
    });
    form_->addRow(table_);
    AddButtons();
    AddState("pdmItemsState");
    Finish();
    resize(1000, 560);
    Read({}, {});
}

void PdmItemsDialog::AddButtons() {
    auto* row = new QHBoxLayout;
    const auto chosen = [this]() { return mayEdit_ && !Chosen(*table_).empty(); };
    AddButton(*row, "pdmItemsNew", tr("New..."), [this]() { return mayEdit_; }, [this]() { Edit(true); });
    AddButton(*row, "pdmItemsEdit", tr("Edit..."), chosen, [this]() { Edit(false); });
    AddButton(*row, "pdmItemsDelete", tr("Delete"), chosen, [this]() { Remove(); });
    AddButton(*row, "pdmItemsExport", tr("Export..."), [this]() { return !contents_.items.empty(); }, [this]() { Export(); });
    row->addStretch();
    form_->addRow(row);
}

void PdmItemsDialog::Read(std::function<void(PdmSession::Access&)> first, const QString& done) {
    Load<Contents>(
        [first = std::move(first)](PdmSession::Access& access) {
            if (first) {
                first(access);
            }
            return Contents{access.client->Items({}).items, !access.client->Settings().numbers.pattern.empty()};
        },
        [this](const Contents& contents) { Show(contents); }, done);
}

void PdmItemsDialog::Show(const Contents& contents) {
    contents_ = contents;
    table_->setRowCount(0);
    for (std::size_t i = 0; i < contents_.items.size(); ++i) {
        const auto& item = contents_.items[i];
        AddLine(*table_, {item.number.starts_with("library:") ? StandardPartName(item.number) : Q(item.number), Q(item.description), SourceText(item.source), Q(item.supplier),
                          Q(item.supplierNumber), ShownCost(item.cost), Q(item.currency), Q(item.unit), Q(item.notes)}, static_cast<Id>(i));
    }
    FitColumns(*table_);
    Filter();
}

void PdmItemsDialog::Filter() {
    const QStringList words = words_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int row = 0; row < table_->rowCount(); ++row) {
        QString all;
        for (int column = 0; column < table_->columnCount(); ++column) {
            all += table_->item(row, column)->text() + QLatin1Char('\n');
        }
        const bool isHidden = !std::ranges::all_of(words, [&all](const QString& word) { return all.contains(word, Qt::CaseInsensitive); });
        table_->setRowHidden(row, isHidden);
        if (isHidden) { // Nobody should change what they do not see.
            for (int column = 0; column < table_->columnCount(); ++column) {
                table_->item(row, column)->setSelected(false);
            }
        }
    }
}

std::vector<Item> PdmItemsDialog::ChosenItems() const {
    std::vector<Item> items;
    for (const Id place : Chosen(*table_)) {
        items.push_back(contents_.items[static_cast<std::size_t>(place)]);
    }
    return items;
}

void PdmItemsDialog::Edit(bool isNew) {
    const auto items = isNew ? std::vector<Item>() : ChosenItems();
    if (!isNew && items.empty()) {
        return;
    }
    PdmItemDialog dialog(items, contents_.isNumbered, this);
    dialog.SuggestCurrency(UsualCurrency(contents_.items));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (isNew && std::ranges::any_of(contents_.items, [&](const Item& item) { return IsSameNumber(item.number, dialog.Items().front().number); })) {
        Say(tr("There is an item with this number already. Edit that one."), true);
        return;
    }
    Read(
        [changed = dialog.Items(), wantsNumber = dialog.WantsNumber()](PdmSession::Access& access) mutable {
            if (wantsNumber) {
                changed.front().number = access.client->TakeNumbers(1).at(0);
            }
            access.client->StoreItems(changed);
        },
        tr("Saved."));
}

void PdmItemsDialog::Remove() {
    std::vector<std::string> numbers;
    for (const auto& item : ChosenItems()) {
        numbers.push_back(item.number);
    }
    if (QMessageBox::question(this, tr("Delete Items"),
                              tr("Delete the records of %1? Files with these numbers stay as they are.")
                                  .arg(numbers.size() == 1 ? Q(numbers.front()) : tr("%1 items").arg(numbers.size()))) == QMessageBox::Yes) {
        Read([numbers](PdmSession::Access& access) { access.client->RemoveItems(numbers); }, tr("Deleted."));
    }
}

void PdmItemsDialog::Export() {
    QList<QStringList> rows{QStringList()};
    for (int column = 0; column < table_->columnCount(); ++column) {
        rows[0] << table_->horizontalHeaderItem(column)->text();
    }
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->isRowHidden(row)) {
            continue;
        }
        QStringList cells;
        for (int column = 0; column < table_->columnCount(); ++column) {
            const auto* cell = table_->item(row, column);
            cells << (column == kCost ? Q(contents_.items[static_cast<std::size_t>(cell->data(Qt::UserRole + 1).toLongLong())].cost) : cell->text());
        }
        rows << cells;
    }
    if (const QString said = SaveTable(*this, tr("Items"), rows, {kCost}); !said.isEmpty()) {
        Say(said, false);
    }
}

} // namespace spark3d::ui::desktop
