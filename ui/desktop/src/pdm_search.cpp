// Find of the Spark Vault tab: looks for files in the whole vault, and keeps searches for the next time.
#include "pdm_search.hpp"

#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }

QString KeyFor(const std::string& vault) { return QStringLiteral("pdm/searches/") + Q(vault); }

/// Whether the file has all these words somewhere, as in Vault::Search
bool HasWords(const FileInfo& file, const QString& words) {
    QString all = Q(file.path) + u'\n' + Q(file.changedBy) + u'\n' + Q(file.checkedOutBy) + u'\n' + Q(file.comment) + u'\n' + Q(NameOf(file.state)) + u'\n' + Q(file.stage) +
                  QStringLiteral("\nrevision ") + Q(file.revision);
    for (const auto& property : file.properties) {
        all += u'\n' + Q(property.second);
    }
    const QStringList list = words.split(u' ', Qt::SkipEmptyParts);
    return std::ranges::all_of(list, [&all](const QString& word) { return all.contains(word, Qt::CaseInsensitive); });
}

} // namespace

std::vector<FileSearch> SavedSearches(const std::string& vault) {
    return SearchesFrom(Settings().value(KeyFor(vault)).toString().toStdString());
}

void SaveSearches(const std::string& vault, const std::vector<FileSearch>& searches) {
    auto settings = Settings();
    if (searches.empty()) {
        settings.remove(KeyFor(vault));
    } else {
        settings.setValue(KeyFor(vault), Q(ToText(searches)));
    }
}

PdmSearchDialog::PdmSearchDialog(std::string vault, std::vector<FileInfo> files, const FileSearch& last, QWidget* parent)
    : PdmDialog("pdmSearchDialog", tr("Find in the Vault"), tr("Find"), parent), vault_(std::move(vault)), files_(std::move(files)),
      saved_(SavedSearches(vault_)) {
    AddFields();
    AddConditions();
    AddSaving();
    count_ = new QLabel(this);
    count_->setObjectName(QStringLiteral("pdmSearchCount"));
    form_->addRow(count_);
    Finish();
    ShowSaved(last.name);
    Show(last);
}

void PdmSearchDialog::AddFields() {
    const auto changed = [this]() { Update(); };
    savedList_ = new QComboBox(this);
    savedList_->setObjectName(QStringLiteral("pdmSavedSearches"));
    delete_ = new QPushButton(tr("Delete"), this);
    delete_->setObjectName(QStringLiteral("pdmDeleteSearch"));
    delete_->setAutoDefault(false);
    auto* saved = new QHBoxLayout;
    saved->addWidget(savedList_, 1);
    saved->addWidget(delete_);
    form_->addRow(tr("Saved search"), saved);
    connect(savedList_, &QComboBox::currentIndexChanged, this, [this](int index) {
        Show(index > 0 ? saved_.at(static_cast<std::size_t>(index) - 1) : FileSearch{});
    });
    connect(delete_, &QPushButton::clicked, this, &PdmSearchDialog::Delete);

    text_ = new QLineEdit(this);
    text_->setObjectName(QStringLiteral("pdmSearchText"));
    text_->setPlaceholderText(tr("In names, comments and properties"));
    form_->addRow(tr("Words"), text_);
    connect(text_, &QLineEdit::textChanged, this, changed);

    type_ = new QComboBox(this);
    type_->setObjectName(QStringLiteral("pdmSearchType"));
    type_->addItem(tr("Any"), QString());
    for (const auto& [name, text] : {std::pair{kPartType, tr("Part")}, std::pair{kAssemblyType, tr("Assembly")}, std::pair{kDrawingType, tr("Drawing")},
                                     std::pair{kPresentationType, tr("Presentation")}}) {
        type_->addItem(text, QString::fromLatin1(name));
    }
    type_->addItem(tr("File of another program"), QString::fromUtf8(kOtherType.data(), static_cast<qsizetype>(kOtherType.size())));
    form_->addRow(tr("Type"), type_);
    connect(type_, &QComboBox::currentIndexChanged, this, changed);

    auto* states = new QHBoxLayout;
    const std::array<QString, 4> names{tr("In work"), tr("In review"), tr("Released"), tr("Obsolete")};
    for (std::size_t i = 0; i < states_.size(); ++i) {
        states_[i] = new QCheckBox(names[i], this);
        states_[i]->setObjectName(QStringLiteral("pdmSearchState%1").arg(i));
        states->addWidget(states_[i]);
        connect(states_[i], &QCheckBox::toggled, this, changed);
    }
    states->addStretch();
    form_->addRow(tr("State"), states);

    std::set<std::string> people;
    for (const auto& file : files_) {
        people.insert(file.changedBy);
        people.insert(file.checkedOutBy);
    }
    people.erase(std::string());
    auto* person = new QHBoxLayout;
    role_ = new QComboBox(this);
    role_->setObjectName(QStringLiteral("pdmSearchRole"));
    role_->addItems({tr("Changed last by"), tr("Checked out by")});
    person_ = new QComboBox(this);
    person_->setObjectName(QStringLiteral("pdmSearchPerson"));
    person_->setEditable(true);
    person_->addItem({});
    for (const auto& name : people) {
        person_->addItem(Q(name));
    }
    person->addWidget(role_);
    person->addWidget(person_, 1);
    form_->addRow(tr("Person"), person);
    connect(role_, &QComboBox::currentIndexChanged, this, changed);
    connect(person_, &QComboBox::editTextChanged, this, changed);

    days_ = new QSpinBox(this);
    days_->setObjectName(QStringLiteral("pdmSearchDays"));
    days_->setRange(0, 9999);
    days_->setSpecialValueText(tr("Any time"));
    days_->setPrefix(tr("Last "));
    days_->setSuffix(tr(" days"));
    form_->addRow(tr("Changed"), days_);
    connect(days_, &QSpinBox::valueChanged, this, changed);
}

void PdmSearchDialog::AddConditions() {
    std::set<std::string> names;
    for (const auto& file : files_) {
        for (const auto& property : file.properties) {
            names.insert(property.first);
        }
    }
    names.erase(std::string(kTypeProperty));
    for (std::size_t i = 0; i < conditions_.size(); ++i) {
        auto& [name, compare, value] = conditions_[i];
        name = new QComboBox(this);
        name->setObjectName(QStringLiteral("pdmSearchProperty%1").arg(i));
        name->setEditable(true);
        name->addItem({});
        for (const auto& each : names) {
            name->addItem(Q(each));
        }
        compare = new QComboBox(this);
        compare->setObjectName(QStringLiteral("pdmSearchCompare%1").arg(i));
        compare->addItems({tr("contains"), tr("is"), tr("is not"), tr("is empty"), tr("is at least"), tr("is at most")}); // In the order of Compare
        value = new QLineEdit(this);
        value->setObjectName(QStringLiteral("pdmSearchValue%1").arg(i));
        auto* line = new QHBoxLayout;
        line->addWidget(name, 2);
        line->addWidget(compare);
        line->addWidget(value, 2);
        form_->addRow(i == 0 ? tr("Property") : tr("and"), line);
        connect(name, &QComboBox::editTextChanged, this, [this]() { Update(); });
        connect(compare, &QComboBox::currentIndexChanged, this, [this]() { Update(); });
        connect(value, &QLineEdit::textChanged, this, [this]() { Update(); });
    }
}

void PdmSearchDialog::AddSaving() {
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("pdmSearchName"));
    name_->setPlaceholderText(tr("To use it again from the list at the left"));
    save_ = new QPushButton(tr("Save"), this);
    save_->setObjectName(QStringLiteral("pdmSaveSearch"));
    save_->setAutoDefault(false);
    auto* line = new QHBoxLayout;
    line->addWidget(name_, 1);
    line->addWidget(save_);
    form_->addRow(tr("Save as"), line);
    connect(name_, &QLineEdit::textChanged, this, [this]() { Update(); });
    connect(save_, &QPushButton::clicked, this, &PdmSearchDialog::Save);
}

FileSearch PdmSearchDialog::Search() const {
    FileSearch search;
    search.text = text_->text().trimmed().toStdString();
    search.type = type_->currentData().toString().toStdString();
    for (std::size_t i = 0; i < states_.size(); ++i) {
        if (states_[i]->isChecked()) {
            search.states.insert(static_cast<State>(i));
        }
    }
    search.role = static_cast<FileSearch::Person>(role_->currentIndex());
    search.person = person_->currentText().trimmed().toStdString();
    search.days = days_->value();
    for (const auto& [name, compare, value] : conditions_) {
        if (const QString property = name->currentText().trimmed(); !property.isEmpty()) {
            const auto how = static_cast<Compare>(compare->currentIndex());
            search.conditions.push_back({property.toStdString(), how, how == Compare::IsEmpty ? std::string() : value->text().trimmed().toStdString()});
        }
    }
    // Still the saved one as long as nothing else was typed
    const auto same = std::ranges::find_if(saved_, [&search](FileSearch each) {
        each.name.clear();
        return each == search;
    });
    if (same != saved_.end()) {
        search.name = same->name;
    }
    return search;
}

void PdmSearchDialog::Show(const FileSearch& search) {
    isShowing_ = true;
    text_->setText(Q(search.text));
    type_->setCurrentIndex(std::max(0, type_->findData(Q(search.type))));
    for (std::size_t i = 0; i < states_.size(); ++i) {
        states_[i]->setChecked(search.states.contains(static_cast<State>(i)));
    }
    role_->setCurrentIndex(static_cast<int>(search.role));
    person_->setEditText(Q(search.person));
    days_->setValue(search.days);
    for (std::size_t i = 0; i < conditions_.size(); ++i) {
        const auto condition = i < search.conditions.size() ? search.conditions[i] : PropertyCondition{};
        conditions_[i].name->setEditText(Q(condition.name));
        conditions_[i].compare->setCurrentIndex(static_cast<int>(condition.compare));
        conditions_[i].value->setText(Q(condition.value));
    }
    name_->setText(Q(search.name));
    isShowing_ = false;
    Update();
}

void PdmSearchDialog::ShowSaved(const std::string& chosen) {
    const QSignalBlocker quiet(savedList_);
    savedList_->clear();
    savedList_->addItem(tr("New search"));
    for (const auto& search : saved_) {
        savedList_->addItem(Q(search.name));
        if (search.name == chosen) {
            savedList_->setCurrentIndex(savedList_->count() - 1);
        }
    }
}

void PdmSearchDialog::Update() {
    if (isShowing_) {
        return;
    }
    const auto search = Search();
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto count = std::ranges::count_if(files_, [&](const FileInfo& file) { return Matches(search, file, now) && HasWords(file, Q(search.text)); });
    count_->setText(tr("%1 of %2 files").arg(count).arg(files_.size()));
    for (const auto& line : conditions_) {
        line.value->setEnabled(line.compare->currentIndex() != static_cast<int>(Compare::IsEmpty));
    }
    save_->setEnabled(!name_->text().trimmed().isEmpty() && !search.IsEmpty());
    delete_->setEnabled(savedList_->currentIndex() > 0);
}

void PdmSearchDialog::Save() {
    auto search = Search();
    search.name = name_->text().trimmed().toStdString();
    const auto old = std::ranges::find(saved_, search.name, &FileSearch::name);
    if (old == saved_.end()) {
        saved_.push_back(search);
        std::ranges::sort(saved_, {}, &FileSearch::name);
    } else {
        *old = search;
    }
    SaveSearches(vault_, saved_);
    ShowSaved(search.name);
    Update();
}

void PdmSearchDialog::Delete() {
    saved_.erase(saved_.begin() + savedList_->currentIndex() - 1);
    SaveSearches(vault_, saved_);
    ShowSaved({});
    name_->clear();
    Update();
}

} // namespace spark3d::ui::desktop
