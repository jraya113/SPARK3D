#include "annotation_rules_dialog.hpp"

#include "annotation_rule_store.hpp"
#include "rule_files.hpp"
#include "spark3d/mbd/checks.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <utility>

namespace spark3d::ui::desktop {

using mbd::AnnotationRule;
using mbd::RuleTarget;
using mbd::RuleWrites;

namespace {

enum Column { TargetColumn,
              FromColumn,
              ToColumn,
              WritesColumn,
              ValueColumn,
              ColumnCount };

/// In the order of RuleTarget
QStringList TargetNames() {
    return {AnnotationRulesDialog::tr("All holes"), AnnotationRulesDialog::tr("Holes for screws"), AnnotationRulesDialog::tr("Threaded holes"),
            AnnotationRulesDialog::tr("Holes with a counterbore or countersink"), AnnotationRulesDialog::tr("Round outer faces"), AnnotationRulesDialog::tr("First datum"),
            AnnotationRulesDialog::tr("Other datums"), AnnotationRulesDialog::tr("Face across from the first datum"), AnnotationRulesDialog::tr("Outer sizes of the part"), AnnotationRulesDialog::tr("All flat faces")};
}

QString NameOf(RuleTarget target, RuleWrites writes) {
    switch (writes) {
    case RuleWrites::Size: return target == RuleTarget::OuterSizes ? AnnotationRulesDialog::tr("Size") : AnnotationRulesDialog::tr("Diameter");
    case RuleWrites::HoleCallout: return AnnotationRulesDialog::tr("Hole callout");
    case RuleWrites::Position: return AnnotationRulesDialog::tr("Position");
    case RuleWrites::Form:
        return target == RuleTarget::Shafts ? AnnotationRulesDialog::tr("Cylindricity") : target == RuleTarget::FirstDatum ? AnnotationRulesDialog::tr("Flatness or cylindricity")
                                                                                                                           : AnnotationRulesDialog::tr("Flatness");
    case RuleWrites::Direction: return target == RuleTarget::OppositeFace ? AnnotationRulesDialog::tr("Parallelism") : AnnotationRulesDialog::tr("Perpendicularity");
    case RuleWrites::Runout: return AnnotationRulesDialog::tr("Runout");
    case RuleWrites::Texture: return AnnotationRulesDialog::tr("Surface texture");
    }
    return {};
}

QStringList UsualValues(RuleWrites writes) {
    switch (writes) {
    case RuleWrites::Size:
    case RuleWrites::HoleCallout: return {QString(), QStringLiteral("H7"), QStringLiteral("H13"), QStringLiteral("+0.2/0"), QStringLiteral("±0.1"), QStringLiteral("exact")};
    case RuleWrites::Position: return {QString::fromLatin1(mbd::kByScrew), QStringLiteral("0.1"), QStringLiteral("0.2"), QStringLiteral("0.3(M)")};
    case RuleWrites::Texture: return {QStringLiteral("Ra 0.8"), QStringLiteral("Ra 1.6"), QStringLiteral("Ra 3.2"), QStringLiteral("Ra 6.3")};
    default: return {QStringLiteral("0.05"), QStringLiteral("0.1"), QStringLiteral("0.2"), QStringLiteral("0.4")};
    }
}

QDoubleSpinBox* MakeRange(double value, const QString& none, const QString& name, QWidget* parent) {
    auto* box = new ValueBox({}, parent);
    box->setObjectName(name);
    box->setDecimals(4);
    box->setRange(0.0, 100000.0);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
    box->setSpecialValueText(none);
    box->setValue(value);
    return box;
}

} // namespace

AnnotationRulesDialog::AnnotationRulesDialog(const std::string& name, RuleSharing sharing, QWidget* parent)
    : QDialog(parent), known_(KnownRules()), sharing_(std::move(sharing)), sharedBefore_(CompanyRules()) {
    for (const auto& each : sharedBefore_) {
        shared_.insert(each.name);
    }
    setObjectName(QStringLiteral("annotationRulesDialog"));
    setWindowTitle(tr("Annotation Rules"));
    resize(900, 680);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    MakeTop(form);
    MakeTable();
    layout->addWidget(table_, 1);

    auto* under = new QHBoxLayout;
    const auto add = [&](const char* id, const QString& text, const QString& tip, auto run) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(QString::fromLatin1(id));
        button->setToolTip(tip);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, run);
        under->addWidget(button);
        changing_.push_back(button);
    };
    add("addRule", tr("Add Rule"), tr("Adds a rule below the selected one"), [this]() { Add(); });
    add("removeRule", tr("Remove"), tr("Removes the selected rule"), [this]() { Remove(); });
    add("ruleUp", tr("Move Up"), tr("Of the rules for the same annotation, the first one that fits counts"), [this]() { Move(-1); });
    add("ruleDown", tr("Move Down"), tr("Of the rules for the same annotation, the first one that fits counts"), [this]() { Move(1); });
    under->addStretch();
    layout->addLayout(under);

    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("rulesMessage"));
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    layout->addWidget(message_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &AnnotationRulesDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    const auto it = std::find_if(known_.begin(), known_.end(), [&](const auto& each) { return each.name == name; });
    now_ = it == known_.end() ? known_.front() : *it;
    FillNames();
    Show(now_);
}

void AnnotationRulesDialog::MakeTop(QFormLayout* form) {
    auto* line = new QHBoxLayout;
    names_ = new QComboBox(this);
    names_->setObjectName(QStringLiteral("rulesName"));
    line->addWidget(names_, 1);
    auto* copy = new QPushButton(tr("Copy..."), this);
    copy->setObjectName(QStringLiteral("copyRules"));
    copy->setToolTip(tr("Makes rules of your own from these"));
    delete_ = new QPushButton(tr("Delete"), this);
    delete_->setObjectName(QStringLiteral("deleteRules"));
    delete_->setToolTip(tr("Deletes these rules from this computer. Annotations that they have written stay"));
    auto* open = new QPushButton(tr("Open..."), this);
    open->setObjectName(QStringLiteral("openRules"));
    open->setToolTip(tr("Takes over rules from a file, also from a table in Excel"));
    auto* save = new QPushButton(tr("Save As..."), this);
    save->setObjectName(QStringLiteral("saveRules"));
    save->setToolTip(tr("Saves these rules as a file for others, or as a table for Excel"));
    for (auto* button : {copy, delete_, open, save}) {
        button->setAutoDefault(false);
        line->addWidget(button);
    }
    form->addRow(tr("Rules:"), line);
    about_ = new QLabel(this);
    about_->setObjectName(QStringLiteral("rulesAbout"));
    about_->setWordWrap(true);
    about_->setTextFormat(Qt::PlainText);
    form->addRow(about_);
    share_ = new QCheckBox(tr("Share with everyone who connects to the vault %1").arg(sharing_.vault), this);
    share_->setObjectName(QStringLiteral("shareRules"));
    share_->setToolTip(tr("Only administrators of the vault can change rules that are shared"));
    share_->setVisible(sharing_.isAllowed);
    form->addRow(share_);

    const auto choice = [&](const char* id, const QString& label, const QStringList& entries) {
        auto* box = new QComboBox(this);
        box->setObjectName(QString::fromLatin1(id));
        box->addItems(entries);
        form->addRow(label, box);
        changing_.push_back(box);
        return box;
    };
    standard_ = choice("rulesStandard", tr("Standard:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    QStringList generals;
    for (const auto value : mbd::kGeneralTolerances) {
        generals << (value == mbd::GeneralTolerance::None         ? tr("None")
                     : value == mbd::GeneralTolerance::ByDecimals ? tr("By the number of decimals")
                                                                  : QString::fromUtf8(mbd::GeneralToleranceText(value)));
    }
    general_ = choice("rulesGeneral", tr("General tolerance:"), generals);
    decimals_ = new QWidget(this);
    auto* row = new QHBoxLayout(decimals_);
    row->setContentsMargins(0, 0, 0, 0);
    const auto value = [&](const char* id, const QString& label, double most) {
        row->addWidget(new QLabel(label, decimals_));
        auto* box = new ValueBox({}, decimals_);
        box->setObjectName(QString::fromLatin1(id));
        box->setDecimals(4);
        box->setRange(0.0, most);
        row->addWidget(box, 1);
        return box;
    };
    lengths_ = {value("rulesDecimals0", tr("X ±"), 1000.0), value("rulesDecimals1", tr("X.X ±"), 1000.0), value("rulesDecimals2", tr("X.XX ±"), 1000.0), value("rulesDecimals3", tr("X.XXX ±"), 1000.0)};
    angle_ = value("rulesAngle", tr("Angles ±"), 90.0);
    angle_->ShowAsNumber(QStringLiteral("°"));
    decimalsLabel_ = new QLabel(tr("By decimals:"), this);
    form->addRow(decimalsLabel_, decimals_);
    changing_.push_back(decimals_);
    unit_ = choice("rulesUnit", tr("Unit of the table:"), {tr("Millimeters"), tr("Inches")});
    unit_->setToolTip(tr("The numbers in the table stay as they are when this changes"));
    notes_ = new QPlainTextEdit(this);
    notes_->setObjectName(QStringLiteral("rulesNotes"));
    notes_->setFixedHeight(56);
    form->addRow(tr("General notes:"), notes_);
    changing_.push_back(notes_);

    connect(names_, &QComboBox::currentIndexChanged, this, &AnnotationRulesDialog::Open);
    connect(copy, &QPushButton::clicked, this, &AnnotationRulesDialog::Copy);
    connect(delete_, &QPushButton::clicked, this, &AnnotationRulesDialog::Delete);
    connect(open, &QPushButton::clicked, this, &AnnotationRulesDialog::OpenFile);
    connect(save, &QPushButton::clicked, this, &AnnotationRulesDialog::SaveFile);
    connect(share_, &QCheckBox::clicked, this, &AnnotationRulesDialog::Share);
    connect(general_, &QComboBox::currentIndexChanged, this, &AnnotationRulesDialog::ShowDecimals);
    connect(unit_, &QComboBox::currentIndexChanged, this, &AnnotationRulesDialog::ShowDecimals);
}

void AnnotationRulesDialog::MakeTable() {
    table_ = new QTableWidget(0, ColumnCount, this);
    table_->setObjectName(QStringLiteral("rulesTable"));
    table_->setHorizontalHeaderLabels({tr("For"), tr("More than"), tr("Up to"), tr("Write"), tr("Value")});
    table_->horizontalHeaderItem(FromColumn)->setToolTip(tr("The diameter of holes and round faces, the longest side of flat faces, and the distance of outer sizes"));
    table_->horizontalHeaderItem(ValueColumn)->setToolTip(tr("Sizes: H7, +0.2/0, ±0.1, exact, or nothing for the general tolerance. Tolerances: 0.1, 0.1(M), or \"by screw\" for a position"));
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (const auto column : {FromColumn, ToColumn}) {
        table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
        table_->setColumnWidth(column, 90);
    }
}

void AnnotationRulesDialog::FillNames() {
    const QSignalBlocker quiet(names_);
    names_->clear();
    for (const auto& each : known_) {
        names_->addItem(QString::fromStdString(each.name));
    }
    names_->setCurrentIndex(names_->findText(QString::fromStdString(now_.name)));
}

void AnnotationRulesDialog::Open(int index) {
    if (index < 0 || index >= static_cast<int>(known_.size())) {
        return;
    }
    const std::string wanted = known_[static_cast<std::size_t>(index)].name;
    if (!Keep()) {
        FillNames();
        return;
    }
    const auto it = std::find_if(known_.begin(), known_.end(), [&](const auto& each) { return each.name == wanted; });
    Show(*it);
}

void AnnotationRulesDialog::Show(const mbd::RuleSet& set) {
    now_ = set;
    const bool isOwn = MayChange(set.name);
    const bool isShared = shared_.contains(set.name);
    QString about = QString::fromStdString(set.about);
    if (isShared) {
        about += QLatin1Char(' ') + tr("Shared by the vault %1.").arg(sharing_.isAllowed ? sharing_.vault : CompanyVault());
    }
    if (!isOwn) {
        about += QLatin1Char(' ') + tr("Choose Copy to change these rules.");
    }
    about_->setText(about.trimmed());
    share_->setChecked(isShared);
    share_->setEnabled(isOwn);
    about_->setVisible(!about_->text().isEmpty());
    standard_->setCurrentIndex(static_cast<int>(set.standard));
    general_->setCurrentIndex(static_cast<int>(std::find(mbd::kGeneralTolerances.begin(), mbd::kGeneralTolerances.end(), set.general) - mbd::kGeneralTolerances.begin()));
    unit_->setCurrentIndex(set.isInch ? 1 : 0);
    ShowDecimals();
    for (std::size_t i = 0; i < lengths_.size(); ++i) {
        lengths_[i]->SetNumber(set.byDecimals.lengths[i]);
    }
    angle_->SetNumber(set.byDecimals.angle);
    notes_->setPlainText(QString::fromStdString(set.notes));
    table_->setRowCount(0);
    for (const auto& rule : set.rules) {
        AddRow(table_->rowCount(), rule);
    }
    for (auto* each : changing_) {
        each->setEnabled(isOwn);
    }
    delete_->setEnabled(isOwn);
    for (int row = 0; row < table_->rowCount(); ++row) {
        for (int column = 0; column < ColumnCount; ++column) {
            table_->cellWidget(row, column)->setEnabled(isOwn);
        }
    }
    message_->clear();
}

void AnnotationRulesDialog::ShowDecimals() {
    const bool isByDecimals = mbd::kGeneralTolerances[static_cast<std::size_t>(std::max(0, general_->currentIndex()))] == mbd::GeneralTolerance::ByDecimals;
    decimals_->setVisible(isByDecimals);
    decimalsLabel_->setVisible(isByDecimals);
    for (auto* box : lengths_) {
        box->ShowAsLength(unit_->currentIndex() == 1 ? document::LengthUnit::Inch : document::LengthUnit::Millimeter);
    }
}

void AnnotationRulesDialog::AddRow(int row, const AnnotationRule& rule) {
    table_->insertRow(row);
    auto* target = new QComboBox(table_);
    target->setObjectName(QStringLiteral("target"));
    target->addItems(TargetNames());
    target->setCurrentIndex(static_cast<int>(rule.target));
    table_->setCellWidget(row, TargetColumn, target);
    table_->setCellWidget(row, FromColumn, MakeRange(rule.from, tr("any"), QStringLiteral("from"), table_));
    table_->setCellWidget(row, ToColumn, MakeRange(rule.to, tr("any"), QStringLiteral("to"), table_));
    auto* writes = new QComboBox(table_);
    writes->setObjectName(QStringLiteral("writes"));
    table_->setCellWidget(row, WritesColumn, writes);
    auto* value = new QComboBox(table_);
    value->setObjectName(QStringLiteral("value"));
    value->setEditable(true);
    value->setInsertPolicy(QComboBox::NoInsert);
    value->lineEdit()->setPlaceholderText(tr("general tolerance"));
    table_->setCellWidget(row, ValueColumn, value);
    for (int column = 0; column < ColumnCount; ++column) {
        table_->cellWidget(row, column)->installEventFilter(this);
    }
    FillWrites(row, rule.writes);
    FillValues(row, QString::fromStdString(rule.value));
    connect(target, &QComboBox::currentIndexChanged, this, [this, target]() {
        const int at = RowOf(target);
        const auto before = RuleAt(at);
        FillWrites(at, before.writes);
        if (RuleAt(at).writes != before.writes) {
            FillValues(at, UsualValues(RuleAt(at).writes).first());
        }
    });
    connect(writes, &QComboBox::currentIndexChanged, this, [this, writes]() { FillValues(RowOf(writes), UsualValues(RuleAt(RowOf(writes)).writes).first()); });
}

/// What the target of the row can have
void AnnotationRulesDialog::FillWrites(int row, RuleWrites chosen) {
    auto* box = static_cast<QComboBox*>(table_->cellWidget(row, WritesColumn));
    const auto target = static_cast<RuleTarget>(static_cast<QComboBox*>(table_->cellWidget(row, TargetColumn))->currentIndex());
    const QSignalBlocker quiet(box);
    box->clear();
    for (const auto writes : {RuleWrites::Size, RuleWrites::HoleCallout, RuleWrites::Position, RuleWrites::Form, RuleWrites::Direction, RuleWrites::Runout, RuleWrites::Texture}) {
        if (mbd::CanWrite(target, writes)) {
            box->addItem(NameOf(target, writes), static_cast<int>(writes));
        }
    }
    box->setCurrentIndex(std::max(0, box->findData(static_cast<int>(chosen))));
}

void AnnotationRulesDialog::FillValues(int row, const QString& value) {
    auto* box = static_cast<QComboBox*>(table_->cellWidget(row, ValueColumn));
    box->clear();
    box->addItems(UsualValues(RuleAt(row).writes));
    box->setEditText(value);
}

AnnotationRule AnnotationRulesDialog::RuleAt(int row) const {
    AnnotationRule out;
    out.target = static_cast<RuleTarget>(static_cast<QComboBox*>(table_->cellWidget(row, TargetColumn))->currentIndex());
    out.from = static_cast<QDoubleSpinBox*>(table_->cellWidget(row, FromColumn))->value();
    out.to = static_cast<QDoubleSpinBox*>(table_->cellWidget(row, ToColumn))->value();
    out.writes = static_cast<RuleWrites>(static_cast<QComboBox*>(table_->cellWidget(row, WritesColumn))->currentData().toInt());
    out.value = static_cast<QComboBox*>(table_->cellWidget(row, ValueColumn))->currentText().trimmed().toStdString();
    return out;
}

mbd::RuleSet AnnotationRulesDialog::Read() const {
    auto out = now_;
    out.standard = static_cast<drawing::DimensionStandard>(standard_->currentIndex());
    out.general = mbd::kGeneralTolerances[static_cast<std::size_t>(general_->currentIndex())];
    out.isInch = unit_->currentIndex() == 1;
    for (std::size_t i = 0; i < lengths_.size(); ++i) {
        out.byDecimals.lengths[i] = lengths_[i]->value();
    }
    out.byDecimals.angle = angle_->value();
    out.notes = notes_->toPlainText().trimmed().toStdString();
    out.rules.clear();
    for (int row = 0; row < table_->rowCount(); ++row) {
        out.rules.push_back(RuleAt(row));
    }
    return out;
}

bool AnnotationRulesDialog::Keep() {
    if (!MayChange(now_.name)) {
        return true;
    }
    auto set = Read();
    for (std::size_t i = 0; i < set.rules.size(); ++i) {
        if (const auto problem = mbd::ProblemOf(set.rules[i]); !problem.empty()) {
            table_->selectRow(static_cast<int>(i));
            message_->setText(tr("Rule %1: %2.").arg(i + 1).arg(QString::fromStdString(problem)));
            return false;
        }
    }
    const auto it = std::find_if(known_.begin(), known_.end(), [&](const auto& each) { return each.name == set.name; });
    if (it != known_.end()) {
        *it = set;
    }
    now_ = std::move(set);
    return true;
}

void AnnotationRulesDialog::Copy() {
    if (!Keep()) {
        return;
    }
    bool isGiven = false;
    const QString name = QInputDialog::getText(this, tr("Copy Rules"), tr("Name of the new rules:"), QLineEdit::Normal, tr("%1, own").arg(QString::fromStdString(now_.name)), &isGiven).trimmed();
    if (!isGiven || name.isEmpty()) {
        return;
    }
    if (names_->findText(name, Qt::MatchFixedString) >= 0) {
        message_->setText(tr("There are already rules with the name %1.").arg(name));
        return;
    }
    auto copy = now_;
    copy.name = name.toStdString();
    copy.about = tr("Made from %1.").arg(QString::fromStdString(now_.name)).toStdString();
    AddSet(std::move(copy));
}

void AnnotationRulesDialog::AddSet(mbd::RuleSet set) {
    known_.push_back(set);
    Show(set);
    FillNames();
}

void AnnotationRulesDialog::OpenFile() {
    if (!Keep()) {
        return;
    }
    QString problem;
    auto read = OpenRuleFile(this, problem);
    message_->setText(problem);
    if (!read) {
        return;
    }
    const auto it = std::find_if(known_.begin(), known_.end(), [&](const auto& each) { return each.name == read->name; });
    if (it == known_.end()) {
        AddSet(std::move(*read));
        return;
    }
    const QString name = QString::fromStdString(read->name);
    if (MayChange(read->name) && QMessageBox::question(this, tr("Open Rules"), tr("There are already rules with the name %1. Replace them? Choose No to keep both.").arg(name)) == QMessageBox::Yes) {
        *it = *read;
        Show(*read);
        FillNames();
        return;
    }
    read->name = FreeName(read->name, known_);
    AddSet(std::move(*read));
}

void AnnotationRulesDialog::SaveFile() {
    if (!Keep()) {
        return;
    }
    QString problem;
    const bool isSaved = SaveRuleFile(this, now_, problem);
    message_->setText(isSaved ? tr("Saved the rules.") : problem);
}

void AnnotationRulesDialog::Share(bool on) {
    if (!Keep()) {
        share_->setChecked(!on);
        return;
    }
    if (on) {
        shared_.insert(now_.name);
    } else {
        shared_.erase(now_.name);
    }
    Show(mbd::RuleSet(now_));
}

bool AnnotationRulesDialog::MayChange(const std::string& name) const { return !AreBuiltIn(name) && (sharing_.isAllowed || !shared_.contains(name)); }

void AnnotationRulesDialog::Delete() {
    std::erase_if(known_, [&](const auto& each) { return each.name == now_.name; });
    shared_.erase(now_.name);
    Show(known_.front());
    FillNames();
}

void AnnotationRulesDialog::Add() {
    const int row = table_->currentRow() < 0 ? table_->rowCount() : table_->currentRow() + 1;
    AddRow(row, {});
    table_->selectRow(row);
    table_->scrollTo(table_->model()->index(row, 0));
}

void AnnotationRulesDialog::Remove() {
    if (table_->currentRow() >= 0) {
        table_->removeRow(table_->currentRow());
    }
}

void AnnotationRulesDialog::Move(int by) {
    const int row = table_->currentRow();
    const int to = row + by;
    if (row < 0 || to < 0 || to >= table_->rowCount()) {
        return;
    }
    const auto rule = RuleAt(row);
    table_->removeRow(row);
    AddRow(to, rule);
    table_->selectRow(to);
}

bool AnnotationRulesDialog::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Wheel) {
        event->ignore(); // Goes on to the table
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

int AnnotationRulesDialog::RowOf(const QWidget* inside) const {
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->cellWidget(row, TargetColumn) == inside || table_->cellWidget(row, WritesColumn) == inside) {
            return row;
        }
    }
    return 0;
}

bool AnnotationRulesDialog::SendShared() {
    std::vector<mbd::RuleSet> wanted;
    std::copy_if(known_.begin(), known_.end(), std::back_inserter(wanted), [&](const auto& each) { return shared_.contains(each.name); });
    std::sort(wanted.begin(), wanted.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    auto before = sharedBefore_;
    std::sort(before.begin(), before.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    if (!sharing_.isAllowed || wanted == before) {
        return true;
    }
    const auto sent = sharing_.send(before, wanted);
    if (!sent) {
        message_->setText(QString::fromStdString(sent.error));
        return false;
    }
    for (const auto& each : wanted) {
        ForgetRules(each.name); // It is the company's now.
    }
    KeepCompanyRules(sharing_.vault, sent.value);
    return true;
}

void AnnotationRulesDialog::accept() {
    // Nothing changes before, on this computer or in the vault.
    if (!Keep() || !SendShared()) {
        return;
    }
    for (const auto& before : KnownRules()) {
        if (std::none_of(known_.begin(), known_.end(), [&](const auto& each) { return each.name == before.name; })) {
            ForgetRules(before.name);
        }
    }
    for (const auto& each : known_) {
        if (!AreBuiltIn(each.name) && !shared_.contains(each.name)) {
            RememberRules(each);
        }
    }
    QDialog::accept();
}

} // namespace spark3d::ui::desktop
