#include "materials_window.hpp"

#include "material_catalog.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

enum Column { kName, kCategory, kDensity, kYoungs, kYield, kTensile, kColumns };

constexpr const char* kAll = "all";
constexpr const char* kFavoriteList = "favorites";
constexpr const char* kOwnList = "own";

/// Sorts as a number. A missing value comes first.
class NumberItem : public QTableWidgetItem {
public:
    explicit NumberItem(std::optional<double> value)
        : QTableWidgetItem(value ? NumberText(*value) : QString()), value_(value.value_or(-1.0)) {
        setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    bool operator<(const QTableWidgetItem& other) const override {
        const auto* number = dynamic_cast<const NumberItem*>(&other);
        return number ? value_ < number->value_ : QTableWidgetItem::operator<(other);
    }

private:
    double value_;
};

void ReadOnlyRows(QTableWidget* table) {
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 8);
}

} // namespace

void MaterialsWindow::AddDetails(QSplitter* parts) {
    auto* details = new QWidget(parts);
    auto* column = new QVBoxLayout(details);
    column->setContentsMargins(6, 0, 0, 0);
    name_ = new QLabel(details);
    name_->setObjectName(QStringLiteral("materialName"));
    name_->setWordWrap(true);
    name_->setTextFormat(Qt::PlainText); // A document from someone else can bring its own texts.
    QFont bold = name_->font();
    bold.setBold(true);
    name_->setFont(bold);
    column->addWidget(name_);
    values_ = new QTableWidget(0, 2, details);
    values_->setObjectName(QStringLiteral("materialValues"));
    ReadOnlyRows(values_);
    values_->setSelectionMode(QAbstractItemView::NoSelection);
    values_->setFocusPolicy(Qt::NoFocus);
    values_->horizontalHeader()->hide();
    values_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    values_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    column->addWidget(values_, 1);
    about_ = new QLabel(details);
    about_->setObjectName(QStringLiteral("materialAbout"));
    about_->setWordWrap(true);
    about_->setTextFormat(Qt::PlainText);
    about_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    column->addWidget(about_);
}

void MaterialsWindow::AddButtons(QVBoxLayout* layout) {
    auto* buttons = new QHBoxLayout;
    const auto addButton = [this, buttons](const char* name, const QString& text, auto run) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, run);
        buttons->addWidget(button);
        return button;
    };
    addButton("newMaterial", tr("New..."), [this]() {
        materials::Material fresh;
        fresh.appearance = "default";
        Edit(fresh, {});
    });
    copy_ = addButton("copyMaterial", tr("Copy..."), [this]() {
        if (const auto* selected = Selected()) {
            auto copy = *selected;
            copy.id.clear();
            copy.aliases.clear();
            copy.name = tr("%1 (copy)").arg(QString::fromStdString(copy.name)).toStdString();
            Edit(copy, {});
        }
    });
    edit_ = addButton("editMaterial", tr("Edit..."), [this]() {
        if (const auto* selected = Selected()) {
            Edit(*selected, QString::fromStdString(selected->name));
        }
    });
    delete_ = addButton("deleteMaterial", tr("Delete"), [this]() { DeleteSelected(); });
    favorite_ = addButton("favoriteMaterial", tr("Add to Favorites"), [this]() { ToggleFavorite(); });
    buttons->addStretch();
    assignButton_ = addButton("assignMaterial", tr("Use for This Document"), [this]() { Assign(); });
    addButton("closeMaterials", tr("Close"), [this]() { reject(); });
    layout->addLayout(buttons);
}

MaterialsWindow::MaterialsWindow(const materials::Material& current, double modelVolumeMm3, QWidget* parent)
    : QDialog(parent), current_(current), volumeMm3_(modelVolumeMm3) {
    setWindowTitle(tr("Materials"));
    setObjectName(QStringLiteral("materialsWindow"));
    resize(1120, 660);
    auto* layout = new QVBoxLayout(this);

    auto* top = new QHBoxLayout;
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("materialSearch"));
    search_->setPlaceholderText(tr("Search by name, number or standard"));
    search_->setClearButtonEnabled(true);
    top->addWidget(search_, 1);
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("materialCount"));
    top->addWidget(count_);
    layout->addLayout(top);

    auto* parts = new QSplitter(this);
    categories_ = new QListWidget(parts);
    categories_->setObjectName(QStringLiteral("materialCategories"));
    table_ = new QTableWidget(0, kColumns, parts);
    table_->setObjectName(QStringLiteral("materialTable"));
    table_->setHorizontalHeaderLabels(
        {tr("Name"), tr("Category"), tr("Density\nkg/m³"), tr("Stiffness\nGPa"), tr("Yield\nMPa"), tr("Tensile\nMPa")});
    ReadOnlyRows(table_);
    table_->horizontalHeader()->setSectionResizeMode(kName, QHeaderView::Stretch);
    table_->setColumnWidth(kCategory, 120);
    for (int column = kDensity; column < kColumns; ++column) {
        table_->setColumnWidth(column, 70);
    }
    table_->setSortingEnabled(true);
    table_->sortByColumn(-1, Qt::AscendingOrder); // The order of the library until a header is clicked

    AddDetails(parts);

    parts->setStretchFactor(1, 1);
    parts->setSizes({175, 610, 310});
    layout->addWidget(parts, 1);

    AddButtons(layout);

    connect(search_, &QLineEdit::textChanged, this, [this]() { FillTable(); });
    connect(categories_, &QListWidget::currentRowChanged, this, [this]() { FillTable(); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this]() { ShowSelected(); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this]() { Assign(); });

    Load();
    Select(QString::fromStdString(current_.name));
    search_->setFocus();
}

void MaterialsWindow::Load() {
    own_ = OwnMaterials();
    favorites_ = FavoriteMaterials();
    shown_ = own_;
    const auto& library = materials::Library();
    const auto isCurrent = [this](const materials::Material& m) { return m == current_; };
    if (std::none_of(own_.begin(), own_.end(), isCurrent) && std::none_of(library.begin(), library.end(), isCurrent)) {
        shown_.push_back(current_); // Only in the document: from another computer, or with older values
    }
    for (const auto& m : library) {
        if (std::none_of(own_.begin(), own_.end(), [&m](const auto& other) { return other.name == m.name; })) {
            shown_.push_back(m);
        }
    }
    FillCategories();
    FillTable();
}

void MaterialsWindow::FillCategories() {
    const QSignalBlocker quiet(categories_);
    const QString before = categories_->currentItem() ? categories_->currentItem()->data(Qt::UserRole).toString() : QString();
    categories_->clear();
    const auto add = [this, &before](const QString& id, const QString& text, auto count) {
        auto* item = new QListWidgetItem(QStringLiteral("%1 (%2)").arg(text).arg(count), categories_);
        item->setData(Qt::UserRole, id);
        if (id == before) {
            categories_->setCurrentItem(item);
        }
    };
    add(QLatin1String(kAll), tr("All"), shown_.size());
    add(QLatin1String(kFavoriteList), tr("Favorites"),
        std::count_if(shown_.begin(), shown_.end(), [this](const auto& m) { return favorites_.contains(QString::fromStdString(m.name)); }));
    add(QLatin1String(kOwnList), tr("My Materials"), own_.size());
    auto names = materials::Categories();
    for (const auto& m : shown_) {
        if (!m.category.empty() && std::find(names.begin(), names.end(), m.category) == names.end()) {
            names.push_back(m.category);
        }
    }
    for (const auto& category : names) {
        add(QStringLiteral("category:") + QString::fromStdString(category), QString::fromStdString(category),
            std::count_if(shown_.begin(), shown_.end(), [&category](const auto& m) { return m.category == category; }));
    }
    if (categories_->currentRow() < 0) {
        categories_->setCurrentRow(0);
    }
}

void MaterialsWindow::FillTable() {
    const auto* chosen = Selected();
    const QString before = chosen ? QString::fromStdString(chosen->name) : QString();
    {
        const QSignalBlocker quiet(table_);
        const QString category = categories_->currentItem()->data(Qt::UserRole).toString();
        const std::string words = search_->text().toStdString();
        table_->setColumnHidden(kCategory, category.startsWith(QLatin1String("category:"))); // It is the same in every row.
        table_->setSortingEnabled(false);                                                    // Rows must not move while they are filled.
        table_->setRowCount(0);
        std::vector<std::size_t> rows;
        for (std::size_t i = 0; i < shown_.size(); ++i) {
            const auto& m = shown_[i];
            const bool inCategory = category == QLatin1String(kAll) ||
                                    (category == QLatin1String(kFavoriteList) && favorites_.contains(QString::fromStdString(m.name))) ||
                                    (category == QLatin1String(kOwnList) && IsOwn(m)) ||
                                    category == QStringLiteral("category:") + QString::fromStdString(m.category);
            if (inCategory && materials::Matches(m, words)) {
                rows.push_back(i);
            }
        }
        table_->setRowCount(static_cast<int>(rows.size()));
        for (int row = 0; row < table_->rowCount(); ++row) {
            const std::size_t index = rows[static_cast<std::size_t>(row)];
            const auto& m = shown_[index];
            const bool hasNamesake = m == current_ && std::any_of(shown_.begin(), shown_.end(), [&m](const auto& other) {
                                         return other.name == m.name && other != m;
                                     });
            const QString shown = QString::fromStdString(m.name);
            auto* name = new QTableWidgetItem(hasNamesake ? tr("%1 (values of this document)").arg(shown) : shown);
            name->setData(Qt::UserRole, static_cast<int>(index));
            name->setToolTip(QString::fromStdString(m.designation));
            if (m == current_) {
                QFont bold = table_->font();
                bold.setBold(true);
                name->setFont(bold);
            }
            table_->setItem(row, kName, name);
            table_->setItem(row, kCategory, new QTableWidgetItem(QString::fromStdString(m.category)));
            table_->setItem(row, kDensity, new NumberItem(m.density));
            table_->setItem(row, kYoungs, new NumberItem(m.youngsModulus ? std::optional(*m.youngsModulus * 1.0e-3) : std::nullopt));
            table_->setItem(row, kYield, new NumberItem(m.yieldStrength));
            table_->setItem(row, kTensile, new NumberItem(m.tensileStrength));
        }
        table_->setSortingEnabled(true);
        count_->setText(tr("%n material(s)", nullptr, table_->rowCount()));
    }
    Select(before);
}

void MaterialsWindow::Select(const QString& name) {
    const std::string wantedName = name.toStdString();
    int wanted = -1;
    for (int row = 0; row < table_->rowCount(); ++row) {
        const auto& m = shown_[static_cast<std::size_t>(table_->item(row, kName)->data(Qt::UserRole).toInt())];
        if (m.name == wantedName && (wanted < 0 || m == current_)) {
            wanted = row;
        }
    }
    if (wanted < 0 && table_->rowCount() > 0) {
        wanted = 0;
    }
    if (wanted >= 0) {
        table_->selectRow(wanted);
        table_->scrollToItem(table_->item(wanted, kName));
    }
    ShowSelected();
}

const materials::Material* MaterialsWindow::Selected() const {
    const auto chosen = table_->selectedItems();
    if (chosen.isEmpty()) {
        return nullptr;
    }
    const int index = table_->item(chosen.front()->row(), kName)->data(Qt::UserRole).toInt();
    return &shown_[static_cast<std::size_t>(index)];
}

bool MaterialsWindow::IsOwn(const materials::Material& material) const {
    return std::any_of(own_.begin(), own_.end(), [&material](const auto& m) { return m == material; });
}

void MaterialsWindow::ShowSelected() {
    const auto* m = Selected();
    const bool own = m && IsOwn(*m);
    copy_->setEnabled(m);
    edit_->setEnabled(own);
    edit_->setToolTip(own || !m ? QString() : tr("The materials of Spark Designer stay as they are. Make a copy to change it."));
    delete_->setEnabled(own);
    favorite_->setEnabled(m);
    favorite_->setText(m && favorites_.contains(QString::fromStdString(m->name)) ? tr("Remove from Favorites") : tr("Add to Favorites"));
    assignButton_->setEnabled(m);
    values_->setRowCount(0);
    if (!m) {
        name_->setText(tr("No material found"));
        about_->clear();
        return;
    }
    name_->setText(QString::fromStdString(m->name));

    const auto add = [this](const QString& label, const QString& value) {
        const int row = values_->rowCount();
        values_->insertRow(row);
        values_->setItem(row, 0, new QTableWidgetItem(label));
        auto* item = new QTableWidgetItem(value);
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        values_->setItem(row, 1, item);
    };
    add(tr("Density"), tr("%1 kg/m³").arg(NumberText(m->density)));
    if (volumeMm3_ > 0.0) {
        add(tr("Mass of this model"), tr("%1 kg").arg(NumberText(volumeMm3_ * 1.0e-9 * m->density)));
    }
    for (const auto& property : materials::Properties()) {
        if (const auto& value = m->*property.value) {
            add(tr(property.label), (NumberText(*value * property.scale) + QLatin1Char(' ') + QString::fromUtf8(property.unit)).trimmed());
        }
    }

    QStringList about;
    for (const auto& text : {m->designation, m->condition, m->note}) {
        if (!text.empty()) {
            about << QString::fromStdString(text);
        }
    }
    if (!m->source.empty()) {
        about << tr("Source: %1").arg(QString::fromStdString(materials::SourceText(*m)));
    }
    about_->setText(about.join(QLatin1Char('\n')));
}

void MaterialsWindow::Edit(materials::Material material, const QString& replaces) {
    const auto taken = [this, &replaces](const materials::Material& m) {
        const QString name = QString::fromStdString(m.name);
        const bool isOther = std::any_of(shown_.begin(), shown_.end(), [&](const auto& other) {
            const QString known = QString::fromStdString(other.name);
            return known.compare(name, Qt::CaseInsensitive) == 0 && known != replaces;
        });
        return isOther ? tr("There is already a material with this name.") : QString();
    };
    const auto edited = EditMaterial(std::move(material), taken, this);
    if (!edited) {
        return;
    }
    const std::string old = replaces.toStdString();
    const auto it = std::find_if(own_.begin(), own_.end(), [&old](const auto& m) { return !old.empty() && m.name == old; });
    if (it != own_.end()) {
        *it = *edited;
    } else {
        own_.push_back(*edited);
    }
    SaveOwnMaterials(own_);
    if (const auto index = favorites_.indexOf(replaces); index >= 0 && !replaces.isEmpty()) {
        favorites_[index] = QString::fromStdString(edited->name);
        SaveFavoriteMaterials(favorites_);
    }
    if (!old.empty() && old == current_.name) {
        current_ = *edited; // The document uses it, so it follows.
        if (assign_) {
            assign_(current_);
        }
    }
    search_->clear();
    Load();
    categories_->setCurrentRow(2); // My Materials
    Select(QString::fromStdString(edited->name));
}

void MaterialsWindow::DeleteSelected() {
    const auto* selected = Selected();
    if (!selected || !IsOwn(*selected)) {
        return;
    }
    const std::string name = selected->name;
    const auto answer = QMessageBox::question(
        this, tr("Delete Material"), tr("Delete %1 from your materials? Documents that use it keep it.").arg(QString::fromStdString(name)));
    if (answer != QMessageBox::Yes) {
        return;
    }
    std::erase_if(own_, [&name](const auto& m) { return m.name == name; });
    SaveOwnMaterials(own_);
    if (favorites_.removeAll(QString::fromStdString(name)) > 0) {
        SaveFavoriteMaterials(favorites_);
    }
    Load();
}

void MaterialsWindow::ToggleFavorite() {
    if (const auto* selected = Selected()) {
        const QString name = QString::fromStdString(selected->name);
        if (favorites_.removeAll(name) == 0) {
            favorites_ << name;
        }
        SaveFavoriteMaterials(favorites_);
        FillCategories();
        FillTable();
    }
}

void MaterialsWindow::Assign() {
    if (const auto* selected = Selected()) {
        const auto material = *selected;
        if (assign_) {
            assign_(material);
        }
        accept();
    }
}

} // namespace spark3d::ui::desktop
