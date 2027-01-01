// Model Rules: checks that the user or the company chose, run over the whole model.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "model_rules.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/model_checks.hpp"
#include "spark3d/ui/files/picked_address.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::CheckKind;
using document::ModelCheck;

enum Column { kRule, kLimit, kLevel, kMessage };

const std::vector<std::pair<CheckKind, QString>>& Rules() {
    static const std::vector<std::pair<CheckKind, QString>> kRules{
        {CheckKind::Healthy, DesktopWorkspace::tr("Everything is without errors")},
        {CheckKind::Closed, DesktopWorkspace::tr("Bodies are closed solids")},
        {CheckKind::HasMaterial, DesktopWorkspace::tr("Every body has a material")},
        {CheckKind::HasProperty, DesktopWorkspace::tr("This property is filled in")},
        {CheckKind::HoleSizes, DesktopWorkspace::tr("Holes only in these diameters, mm")},
        {CheckKind::LeastHole, DesktopWorkspace::tr("Smallest hole, mm")},
        {CheckKind::DeepestHole, DesktopWorkspace::tr("Deepest hole, in diameters")},
        {CheckKind::InnerRadius, DesktopWorkspace::tr("Smallest radius in inner corners, mm")},
        {CheckKind::FitsInto, DesktopWorkspace::tr("Fits into, mm")},
        {CheckKind::MostMass, DesktopWorkspace::tr("Largest mass, kg")},
        {CheckKind::Formula, DesktopWorkspace::tr("This is true for the parameters")}};
    return kRules;
}

bool TakesNumber(CheckKind kind) {
    return kind == CheckKind::LeastHole || kind == CheckKind::DeepestHole || kind == CheckKind::InnerRadius || kind == CheckKind::MostMass;
}

bool TakesText(CheckKind kind) {
    return kind == CheckKind::HasProperty || kind == CheckKind::HoleSizes || kind == CheckKind::FitsInto || kind == CheckKind::Formula;
}

/// The window for the rules of model checks
class CheckEditing {
public:
    CheckEditing(QWidget* parent, const std::vector<ModelCheck>& before) : parent_(parent), before_(before) {}

    std::optional<std::vector<ModelCheck>> Run();

private:
    static QString Tr(const char* text);
    void Show(const ModelCheck& check);
    void Fill(const std::vector<ModelCheck>& checks);
    /// Reads the table, and says what is wrong in it.
    std::optional<std::vector<ModelCheck>> ReadChecks();
    void BuildButtons();
    void OnOpen();
    void OnSave();

    QWidget* parent_;
    const std::vector<ModelCheck>& before_;
    QDialog dialog_{parent_};
    QVBoxLayout* layout_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* note_ = nullptr;
    QComboBox* kinds_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* open_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* usual_ = nullptr;
    QPushButton* ok_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QString files_;
};

std::optional<std::vector<ModelCheck>> CheckEditing::Run() {
    dialog_.setObjectName(QStringLiteral("rulesOfModel"));
    dialog_.setWindowTitle(Tr("Edit Model Rules"));
    dialog_.resize(760, 460);
    layout_ = new QVBoxLayout(&dialog_);
    auto* hint = new QLabel(
        Tr("Check the rules that every model has to keep. They apply to all documents on this computer. Export them to hand them on."),
        &dialog_);
    hint->setWordWrap(true);
    layout_->addWidget(hint);
    table_ = new QTableWidget(0, 4, &dialog_);
    table_->setObjectName(QStringLiteral("modelRules"));
    table_->setHorizontalHeaderLabels({Tr("Rule"), Tr("Limit"), Tr("Counts as"), Tr("What to say")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(kLimit, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(kMessage, QHeaderView::Stretch);
    table_->setColumnWidth(kLimit, 150);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout_->addWidget(table_);

    note_ = new QLabel(&dialog_);
    note_->setObjectName(QStringLiteral("rulesNote"));
    note_->setTextFormat(Qt::PlainText);
    note_->setWordWrap(true);

    BuildButtons();

    files_ = Tr("Model Rules (*.json)");
    QObject::connect(add_, &QPushButton::clicked, &dialog_, [&]() {
        ModelCheck check;
        check.kind = static_cast<CheckKind>(kinds_->currentData().toInt());
        check.value = 1.0;
        Show(check);
        table_->setCurrentCell(table_->rowCount() - 1, kLimit);
    });
    QObject::connect(remove_, &QPushButton::clicked, &dialog_, [&]() {
        if (table_->currentRow() >= 0) {
            table_->removeRow(table_->currentRow());
        }
    });
    QObject::connect(usual_, &QPushButton::clicked, &dialog_, [&]() { Fill(document::UsualChecks()); });
    QObject::connect(open_, &QPushButton::clicked, &dialog_, [this] { OnOpen(); });
    QObject::connect(save_, &QPushButton::clicked, &dialog_, [this] { OnSave(); });
    std::optional<std::vector<ModelCheck>> result;
    QObject::connect(ok_, &QPushButton::clicked, &dialog_, [&]() {
        result = ReadChecks();
        if (result) {
            dialog_.accept();
        }
    });
    QObject::connect(cancel_, &QPushButton::clicked, &dialog_, &QDialog::reject);
    return dialog_.exec() == QDialog::Accepted ? result : std::nullopt;
}

QString CheckEditing::Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

void CheckEditing::Show(const ModelCheck& check) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    const auto rule = std::find_if(Rules().begin(), Rules().end(), [&check](const auto& each) { return each.first == check.kind; });
    auto* name = new QTableWidgetItem(rule == Rules().end() ? QString() : rule->second);
    name->setFlags((name->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
    name->setCheckState(check.isOn ? Qt::Checked : Qt::Unchecked);
    name->setData(Qt::UserRole, static_cast<int>(check.kind));
    table_->setItem(row, kRule, name);
    auto* limit = new QTableWidgetItem(TakesNumber(check.kind) ? QString::number(check.value) : QString::fromStdString(check.text));
    if (!TakesNumber(check.kind) && !TakesText(check.kind)) {
        limit->setFlags(Qt::NoItemFlags);
    }
    table_->setItem(row, kLimit, limit);
    auto* level = new QComboBox(table_);
    level->addItems({Tr("Error"), Tr("Warning")});
    level->setCurrentIndex(check.isError ? 0 : 1);
    table_->setCellWidget(row, kLevel, level);
    table_->setItem(row, kMessage, new QTableWidgetItem(QString::fromStdString(check.message)));
}

void CheckEditing::Fill(const std::vector<ModelCheck>& checks) {
    table_->setRowCount(0);
    for (const auto& check : checks) {
        Show(check);
    }
}

std::optional<std::vector<ModelCheck>> CheckEditing::ReadChecks() {
    std::vector<ModelCheck> out;
    for (int row = 0; row < table_->rowCount(); ++row) {
        ModelCheck check;
        check.kind = static_cast<CheckKind>(table_->item(row, kRule)->data(Qt::UserRole).toInt());
        check.isOn = table_->item(row, kRule)->checkState() == Qt::Checked;
        const QString limit = table_->item(row, kLimit)->text().trimmed();
        bool isFine = true;
        if (TakesNumber(check.kind)) {
            check.value = limit.toDouble(&isFine);
            isFine = isFine && check.value > 0.0;
        } else if (TakesText(check.kind)) {
            check.text = limit.toStdString();
            isFine = !limit.isEmpty();
        }
        if (!isFine && check.isOn) {
            table_->setCurrentCell(row, kLimit);
            note_->setText(TakesNumber(check.kind) ? Tr("Type a number above 0 for the limit.") : Tr("Type a limit for this rule, or uncheck it."));
            return std::nullopt;
        }
        check.isError = qobject_cast<QComboBox*>(table_->cellWidget(row, kLevel))->currentIndex() == 0;
        check.message = table_->item(row, kMessage)->text().trimmed().toStdString();
        out.push_back(std::move(check));
    }
    note_->clear();
    return out;
}

void CheckEditing::BuildButtons() {
    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text) {
        auto* out = new QPushButton(text, &dialog_);
        out->setObjectName(QString::fromLatin1(name));
        out->setAutoDefault(false);
        row->addWidget(out);
        return out;
    };
    kinds_ = new QComboBox(&dialog_);
    kinds_->setObjectName(QStringLiteral("newRule"));
    for (const auto& [kind, text] : Rules()) {
        kinds_->addItem(text, static_cast<int>(kind));
    }
    row->addWidget(kinds_);
    add_ = button("addRule", Tr("Add"));
    remove_ = button("removeRule", Tr("Remove"));
    row->addStretch();
    open_ = button("importRules", Tr("Import\u2026"));
    save_ = button("exportRules", Tr("Export\u2026"));
    layout_->addLayout(row);
    layout_->addWidget(note_);
    row = new QHBoxLayout;
    usual_ = button("usualRules", Tr("Usual Rules"));
    row->addStretch();
    ok_ = button("keepRules", Tr("OK"));
    cancel_ = button("cancelRules", Tr("Cancel"));
    layout_->addLayout(row);
    ok_->setDefault(true);
    Fill(before_);
}

void CheckEditing::OnOpen() {
    const QString path = files::OpenFileName(&dialog_, Tr("Import Model Rules"), {}, files_);
    if (path.isEmpty()) {
        return;
    }
    picked::File file(path);
    constexpr qint64 kMost = 1024 * 1024;
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMost) {
        note_->setText(Tr("The file cannot be read."));
        return;
    }
    const auto checks = document::ParseChecks(file.read(kMost).toStdString());
    note_->setText(checks ? QString() : QString::fromStdString(checks.error));
    if (checks) {
        Fill(checks.value);
    }
}

void CheckEditing::OnSave() {
    const auto checks = ReadChecks();
    if (!checks) {
        return;
    }
    const QString path = files::SaveFileName(&dialog_, Tr("Export Model Rules"), QStringLiteral("model-rules.json"), files_);
    if (path.isEmpty()) {
        return;
    }
    const auto saved = WritePickedText(path, QByteArray::fromStdString(document::SerializeChecks(*checks)));
    note_->setText(saved ? Tr("Exported the rules.") : Tr("The file cannot be written."));
}

/// The window with the list of rules. Nothing when the user cancels.
std::optional<std::vector<ModelCheck>> EditChecks(QWidget* parent, const std::vector<ModelCheck>& before) {
    return CheckEditing(parent, before).Run();
}

} // namespace

void DesktopWorkspace::OnCheckRules() {
    if (!RequireBodies()) {
        return;
    }
    auto checks = KeptModelRules();
    document::CheckSources sources;
    sources.materialOf = [this](const std::string& bodyId) {
        const auto features = session_.ListFeatures();
        const auto placed = document::ComponentOfBody(features, bodyId);
        if (placed.component && placed.component->component) {
            return MaterialOfBody(bodyId).name;
        }
        const auto own = document::BodyMaterials(session_);
        const auto found = own.find(bodyId);
        return found == own.end() ? std::string() : found->second;
    };
    sources.densityOf = [this](const std::string& bodyId) { return MaterialOfBody(bodyId).density; };

    ParameterDialog panel(tr("Model Rules"), this);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* summary = panel.AddNote(QStringLiteral("summary"));
    auto* list = panel.AddList(QStringLiteral("findings"), tr("Click one to see where it is:"), false);
    list->setWordWrap(true);
    auto* edit = panel.AddButton(QStringLiteral("editRules"), tr("Edit Rules\u2026"));
    panel.OnlyClose();
    std::vector<document::CheckFinding> findings;
    const auto check = [&]() {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        findings = document::RunChecks(session_, checks, sources);
        QApplication::restoreOverrideCursor();
        const QSignalBlocker quiet(list);
        list->clear();
        int errors = 0;
        for (const auto& finding : findings) {
            const bool isError = checks.at(finding.check).isError;
            errors += isError ? 1 : 0;
            list->addItem(tr("%1: %2").arg(isError ? tr("Error") : tr("Warning"), QString::fromStdString(finding.text)));
        }
        const auto active = std::count_if(checks.begin(), checks.end(), [](const auto& each) { return each.isOn; });
        summary->setText(findings.empty() ? tr("The model keeps all %1 rules.").arg(active)
                                          : tr("Errors: %1. Warnings: %2.").arg(errors).arg(static_cast<int>(findings.size()) - errors));
        panel.SetShown(list, !findings.empty());
    };
    connect(list, &QListWidget::currentRowChanged, &panel, [&](int row) {
        if (row < 0 || row >= static_cast<int>(findings.size()) || !viewport_) {
            return;
        }
        const auto& finding = findings[static_cast<std::size_t>(row)];
        std::vector<viewport::SelectionInfo> items;
        const auto add = [&](viewport::SelectionKind kind, const std::string& id) {
            viewport::SelectionInfo item;
            item.kind = kind;
            item.bodyId = finding.bodyId;
            item.subId = id;
            items.push_back(std::move(item));
        };
        for (const auto& face : finding.faceIds) {
            add(viewport::SelectionKind::Face, face);
        }
        for (const auto& edge : finding.edgeIds) {
            add(viewport::SelectionKind::Edge, edge);
        }
        if (items.empty() && !finding.bodyId.empty()) {
            add(viewport::SelectionKind::Body, {});
        }
        viewport_->SetSelectedItems(items);
    });
    connect(edit, &QPushButton::clicked, &panel, [&]() {
        if (auto edited = EditChecks(this, checks)) {
            checks = std::move(*edited);
            KeepModelRules(checks);
            check();
        }
    });
    check();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
