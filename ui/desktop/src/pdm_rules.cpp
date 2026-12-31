// Rights in a folder, states with own names, and patterns for some files.
#include "pdm_rules.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

QString Q(const std::string& text) { return QString::fromStdString(text); }

QLabel* Note(const QString& text, QWidget* parent) {
    auto* note = new QLabel(text, parent);
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    return note;
}

/// A field in a line of a table
template <typename Field>
Field* InTable(QTableWidget& table, int row, int column, const char* name) {
    auto* field = new Field(&table);
    field->setObjectName(QStringLiteral("%1:%2").arg(QString::fromLatin1(name)).arg(row));
    table.setCellWidget(row, column, field);
    return field;
}

template <typename Field>
Field* FieldAt(const QTableWidget& table, int row, int column) {
    return static_cast<Field*>(table.cellWidget(row, column));
}

void Choose(QComboBox& box, const QVariant& data) {
    box.setCurrentIndex(std::max(box.findData(data), 0));
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Rights

PdmFolderRightsDialog::PdmFolderRightsDialog(PdmSession& session, Id folder, const QString& path, QWidget* parent)
    : PdmListDialog("pdmFolderRightsDialog", tr("Rights for the Folder %1").arg(path), session, parent), folder_(folder) {
    form_->addRow(Note(tr("These rights count in this folder and all folders in it, in place of those of the whole vault. "
                          "Administrators may do everything in every folder."), this));
    table_ = AddTable("pdmFolderRights", {tr("User"), tr("May")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->setColumnWidth(1, 260);
    table_->setMinimumHeight(220);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    form_->addRow(table_);
    AddState("pdmFolderRightsState");
    Finish();
    resize(580, sizeHint().height());
    Read(nullptr, {});
}

void PdmFolderRightsDialog::Read(const std::vector<FolderRight>* wanted, const QString& done) {
    const bool change = wanted != nullptr;
    Load<Contents>(
        [folder = folder_, change, rights = change ? *wanted : std::vector<FolderRight>()](PdmSession::Access& access) {
            if (change) {
                access.client->SetRightsOfFolder(folder, rights);
            }
            return Contents{access.client->Users(), access.client->RightsOfFolder(folder)};
        },
        [this](const Contents& contents) { Show(contents); }, done);
}

void PdmFolderRightsDialog::Show(const Contents& contents) {
    rights_ = contents.rights;
    table_->setRowCount(0);
    AddUser({}, tr("Everyone else"));
    for (const auto& user : contents.users) {
        if (user.role != Role::Administrator) {
            AddUser(user.name, Q(user.name));
        }
    }
}

void PdmFolderRightsDialog::AddUser(const std::string& user, const QString& name) {
    const int row = table_->rowCount();
    AddLine(*table_, {name, QString()}, row);
    auto* role = new QComboBox(table_);
    role->setObjectName(QStringLiteral("right:") + Q(user));
    role->addItem(user.empty() ? tr("As in the folder around it") : tr("As everyone else"), kAsElsewhere);
    role->addItem(tr("No access"), kNoAccess);
    role->addItem(tr("View and get files"), static_cast<int>(Role::Viewer));
    role->addItem(tr("Change files"), static_cast<int>(Role::Editor));
    role->addItem(tr("Change and release files"), static_cast<int>(Role::Approver));
    const auto set = std::ranges::find_if(rights_, [&](const FolderRight& right) { return Q(right.user).compare(Q(user), Qt::CaseInsensitive) == 0; });
    Choose(*role, set == rights_.end() ? kAsElsewhere : set->role);
    table_->setCellWidget(row, 1, role);
    connect(role, &QComboBox::activated, this, [this, user, role]() { Change(user, role->currentData().toInt()); });
}

void PdmFolderRightsDialog::Change(const std::string& user, int role) {
    auto wanted = rights_;
    std::erase_if(wanted, [&user](const FolderRight& right) { return Q(right.user).compare(Q(user), Qt::CaseInsensitive) == 0; });
    if (role != kAsElsewhere) {
        wanted.push_back({user, role});
    }
    Read(&wanted, user.empty() ? tr("Changed the rights of everyone else.") : tr("Changed the rights of %1.").arg(Q(user)));
}

// ---------------------------------------------------------------------------------------------
// A state with a name of its own

PdmStageDialog::PdmStageDialog(const std::vector<services::pdm::Stage>& stages, const QString& files, QWidget* parent)
    : PdmDialog("pdmStageDialog", tr("Own State"), tr("Set"), parent) {
    form_->addRow(Note(files, this));
    stage_ = new QComboBox(this);
    stage_->setObjectName(QStringLiteral("pdmStage"));
    for (const auto& stage : stages) {
        stage_->addItem(tr("%1 (%2)").arg(Q(stage.name), Q(NameOf(stage.state))), Q(stage.name));
    }
    stage_->addItem(tr("None, only the usual state"), QString());
    form_->addRow(tr("State"), stage_);
    comment_ = new QPlainTextEdit(this);
    comment_->setObjectName(QStringLiteral("pdmStageComment"));
    comment_->setTabChangesFocus(true);
    comment_->setMaximumHeight(90);
    form_->addRow(tr("Comment"), comment_);
    Finish();
}

std::string PdmStageDialog::Stage() const {
    return stage_->currentData().toString().toStdString();
}

std::string PdmStageDialog::Comment() const {
    return comment_->toPlainText().trimmed().toStdString();
}

// ---------------------------------------------------------------------------------------------
// Patterns and states of the vault

PdmVaultRulesDialog::PdmVaultRulesDialog(const VaultSettings& settings, FolderChoices folders, QWidget* parent)
    : PdmDialog("pdmVaultRulesDialog", tr("More Patterns and States"), tr("OK"), parent), settings_(settings), folders_(std::move(folders)) {
    form_->addRow(Note(tr("Part numbers for some files only. The first line that fits a new file counts. All others get the usual pattern."), this));
    patterns_ = MakeTable("pdmPatterns", {tr("Pattern, # for a digit"), tr("Next number"), tr("For"), tr("In the folder")},
                          [this]() { AddPattern({}); });
    form_->addRow(Note(tr("States with names of your own. What may be done with a file in such a state is up to the usual state."), this));
    stages_ = MakeTable("pdmStages", {tr("Name"), tr("Usual state"), tr("Who may set it")}, [this]() { AddStage({}); });
    for (const auto& rule : settings.numberRules) {
        AddPattern(rule);
    }
    for (const auto& stage : settings.stages) {
        AddStage(stage);
    }
    Finish();
    resize(720, sizeHint().height());
}

QTableWidget* PdmVaultRulesDialog::MakeTable(const char* name, const QStringList& columns, std::function<void()> add) {
    auto* table = new QTableWidget(0, static_cast<int>(columns.size()), this);
    table->setObjectName(QString::fromLatin1(name));
    table->setHorizontalHeaderLabels(columns);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setMinimumHeight(140);
    form_->addRow(table);
    auto* row = new QHBoxLayout;
    const auto button = [&](const QString& ending, const QString& text, std::function<void()> run) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QString::fromLatin1(name) + ending);
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, this, std::move(run));
        row->addWidget(made);
    };
    button(QStringLiteral("Add"), tr("Add"), std::move(add));
    button(QStringLiteral("Remove"), tr("Remove"), [table]() { // The line that was used last, or the one at the end
        const int current = table->currentRow();
        table->removeRow(current >= 0 ? current : table->rowCount() - 1);
    });
    row->addStretch();
    form_->addRow(row);
    return table;
}

void PdmVaultRulesDialog::AddPattern(const NumberRule& rule) {
    const int row = patterns_->rowCount();
    patterns_->insertRow(row);
    auto* pattern = InTable<QLineEdit>(*patterns_, row, 0, "pattern");
    pattern->setMaxLength(40);
    pattern->setText(Q(rule.numbers.pattern));
    pattern->setPlaceholderText(QStringLiteral("A-#####"));
    auto* next = InTable<QLineEdit>(*patterns_, row, 1, "next");
    next->setMaxLength(12);
    next->setInputMethodHints(Qt::ImhDigitsOnly);
    next->setText(QString::number(rule.numbers.next));
    auto* type = InTable<QComboBox>(*patterns_, row, 2, "type");
    type->addItem(tr("Parts and assemblies"), QString());
    type->addItem(tr("Parts"), QString::fromLatin1(kPartType));
    type->addItem(tr("Assemblies"), QString::fromLatin1(kAssemblyType));
    Choose(*type, Q(rule.type));
    auto* folder = InTable<QComboBox>(*patterns_, row, 3, "folder");
    folder->addItem(tr("(whole vault)"), QVariant::fromValue(Id{0}));
    for (const auto& [id, path] : folders_) {
        folder->addItem(path, QVariant::fromValue(id));
    }
    if (folder->findData(QVariant::fromValue(rule.folder)) < 0) { // Archived, or deleted
        folder->addItem(tr("(a folder that is gone)"), QVariant::fromValue(rule.folder));
    }
    Choose(*folder, QVariant::fromValue(rule.folder));
}

void PdmVaultRulesDialog::AddStage(const services::pdm::Stage& stage) {
    const int row = stages_->rowCount();
    stages_->insertRow(row);
    auto* name = InTable<QLineEdit>(*stages_, row, 0, "stage");
    name->setMaxLength(40);
    name->setText(Q(stage.name));
    auto* state = InTable<QComboBox>(*stages_, row, 1, "state");
    for (const State one : {State::InWork, State::InReview, State::Released, State::Obsolete}) {
        state->addItem(Q(NameOf(one)), static_cast<int>(one));
    }
    Choose(*state, static_cast<int>(stage.state));
    auto* role = InTable<QComboBox>(*stages_, row, 2, "role");
    role->addItem(tr("Who may change files"), static_cast<int>(Role::Editor));
    role->addItem(tr("Who may release files"), static_cast<int>(Role::Approver));
    role->addItem(tr("Administrators"), static_cast<int>(Role::Administrator));
    Choose(*role, static_cast<int>(stage.role));
}

VaultSettings PdmVaultRulesDialog::Settings() const {
    auto settings = settings_;
    settings.numberRules.clear();
    for (int row = 0; row < patterns_->rowCount(); ++row) {
        const auto text = [&](int column) { return FieldAt<QLineEdit>(*patterns_, row, column)->text().trimmed(); };
        const auto chosen = [&](int column) { return FieldAt<QComboBox>(*patterns_, row, column)->currentData(); };
        settings.numberRules.push_back({{text(0).toStdString(), text(1).toLongLong()}, chosen(2).toString().toStdString(), chosen(3).toLongLong()});
    }
    settings.stages.clear();
    for (int row = 0; row < stages_->rowCount(); ++row) {
        const auto chosen = [&](int column) { return FieldAt<QComboBox>(*stages_, row, column)->currentData().toInt(); };
        settings.stages.push_back({FieldAt<QLineEdit>(*stages_, row, 0)->text().simplified().toStdString(), static_cast<State>(chosen(1)), static_cast<Role>(chosen(2))});
    }
    return settings;
}

QString PdmVaultRulesDialog::Problem() const {
    const auto problem = SettingsProblem(Settings());
    return problem ? Q(*problem) : QString();
}

} // namespace spark3d::ui::desktop
