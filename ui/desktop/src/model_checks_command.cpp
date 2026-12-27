// Model Rules: checks that the user or the company chose, run over the whole model.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/model_checks.hpp"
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
#include <QSaveFile>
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

const QString& ChecksKey() {
    static const QString kKey = QStringLiteral("checks/rules");
    return kKey;
}

/// The rules of the user, or else the usual ones.
std::vector<ModelCheck> KeptChecks() {
    const auto kept = document::ParseChecks(Settings().value(ChecksKey()).toString().toStdString());
    return kept ? kept.value : document::UsualChecks();
}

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

/// The window with the list of rules. Nothing when the user cancels.
std::optional<std::vector<ModelCheck>> EditChecks(QWidget* parent, const std::vector<ModelCheck>& before) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("rulesOfModel"));
    dialog.setWindowTitle(tr("Edit Model Rules"));
    dialog.resize(760, 460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Check the rules that every model has to keep. They apply to all documents on this computer. Export them to hand them on."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* table = new QTableWidget(0, 4, &dialog);
    table->setObjectName(QStringLiteral("modelRules"));
    table->setHorizontalHeaderLabels({tr("Rule"), tr("Limit"), tr("Counts as"), tr("What to say")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(kLimit, QHeaderView::Interactive);
    table->horizontalHeader()->setSectionResizeMode(kMessage, QHeaderView::Stretch);
    table->setColumnWidth(kLimit, 150);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table);

    const auto show = [&](const ModelCheck& check) {
        const int row = table->rowCount();
        table->insertRow(row);
        const auto rule = std::find_if(Rules().begin(), Rules().end(), [&check](const auto& each) { return each.first == check.kind; });
        auto* name = new QTableWidgetItem(rule == Rules().end() ? QString() : rule->second);
        name->setFlags((name->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
        name->setCheckState(check.isOn ? Qt::Checked : Qt::Unchecked);
        name->setData(Qt::UserRole, static_cast<int>(check.kind));
        table->setItem(row, kRule, name);
        auto* limit = new QTableWidgetItem(TakesNumber(check.kind) ? QString::number(check.value) : QString::fromStdString(check.text));
        if (!TakesNumber(check.kind) && !TakesText(check.kind)) {
            limit->setFlags(Qt::NoItemFlags);
        }
        table->setItem(row, kLimit, limit);
        auto* level = new QComboBox(table);
        level->addItems({tr("Error"), tr("Warning")});
        level->setCurrentIndex(check.isError ? 0 : 1);
        table->setCellWidget(row, kLevel, level);
        table->setItem(row, kMessage, new QTableWidgetItem(QString::fromStdString(check.message)));
    };
    const auto fill = [&](const std::vector<ModelCheck>& checks) {
        table->setRowCount(0);
        for (const auto& check : checks) {
            show(check);
        }
    };
    auto* note = new QLabel(&dialog);
    note->setObjectName(QStringLiteral("rulesNote"));
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    // Reads the table, and says what is wrong in it.
    const auto read = [&]() -> std::optional<std::vector<ModelCheck>> {
        std::vector<ModelCheck> out;
        for (int row = 0; row < table->rowCount(); ++row) {
            ModelCheck check;
            check.kind = static_cast<CheckKind>(table->item(row, kRule)->data(Qt::UserRole).toInt());
            check.isOn = table->item(row, kRule)->checkState() == Qt::Checked;
            const QString limit = table->item(row, kLimit)->text().trimmed();
            bool isFine = true;
            if (TakesNumber(check.kind)) {
                check.value = limit.toDouble(&isFine);
                isFine = isFine && check.value > 0.0;
            } else if (TakesText(check.kind)) {
                check.text = limit.toStdString();
                isFine = !limit.isEmpty();
            }
            if (!isFine && check.isOn) {
                table->setCurrentCell(row, kLimit);
                note->setText(TakesNumber(check.kind) ? tr("Type a number above 0 for the limit.") : tr("Type a limit for this rule, or uncheck it."));
                return std::nullopt;
            }
            check.isError = qobject_cast<QComboBox*>(table->cellWidget(row, kLevel))->currentIndex() == 0;
            check.message = table->item(row, kMessage)->text().trimmed().toStdString();
            out.push_back(std::move(check));
        }
        note->clear();
        return out;
    };

    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text) {
        auto* out = new QPushButton(text, &dialog);
        out->setObjectName(QString::fromLatin1(name));
        out->setAutoDefault(false);
        row->addWidget(out);
        return out;
    };
    auto* kinds = new QComboBox(&dialog);
    kinds->setObjectName(QStringLiteral("newRule"));
    for (const auto& [kind, text] : Rules()) {
        kinds->addItem(text, static_cast<int>(kind));
    }
    row->addWidget(kinds);
    auto* add = button("addRule", tr("Add"));
    auto* remove = button("removeRule", tr("Remove"));
    row->addStretch();
    auto* open = button("importRules", tr("Import\u2026"));
    auto* save = button("exportRules", tr("Export\u2026"));
    layout->addLayout(row);
    layout->addWidget(note);
    row = new QHBoxLayout;
    auto* usual = button("usualRules", tr("Usual Rules"));
    row->addStretch();
    auto* ok = button("keepRules", tr("OK"));
    auto* cancel = button("cancelRules", tr("Cancel"));
    layout->addLayout(row);
    ok->setDefault(true);
    fill(before);

    const QString files = tr("Model Rules (*.json)");
    QObject::connect(add, &QPushButton::clicked, &dialog, [&]() {
        ModelCheck check;
        check.kind = static_cast<CheckKind>(kinds->currentData().toInt());
        check.value = 1.0;
        show(check);
        table->setCurrentCell(table->rowCount() - 1, kLimit);
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&]() {
        if (table->currentRow() >= 0) {
            table->removeRow(table->currentRow());
        }
    });
    QObject::connect(usual, &QPushButton::clicked, &dialog, [&]() { fill(document::UsualChecks()); });
    QObject::connect(open, &QPushButton::clicked, &dialog, [&]() {
        const QString path = files::OpenFileName(&dialog, tr("Import Model Rules"), {}, files);
        if (path.isEmpty()) {
            return;
        }
        QFile file(path);
        constexpr qint64 kMost = 1024 * 1024;
        if (!file.open(QIODevice::ReadOnly) || file.size() > kMost) {
            note->setText(tr("The file cannot be read."));
            return;
        }
        const auto checks = document::ParseChecks(file.read(kMost).toStdString());
        note->setText(checks ? QString() : QString::fromStdString(checks.error));
        if (checks) {
            fill(checks.value);
        }
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&]() {
        const auto checks = read();
        if (!checks) {
            return;
        }
        const QString path = files::SaveFileName(&dialog, tr("Export Model Rules"), QStringLiteral("model-rules.json"), files);
        if (path.isEmpty()) {
            return;
        }
        QSaveFile file(path);
        const bool isSaved = file.open(QIODevice::WriteOnly) && file.write(QByteArray::fromStdString(document::SerializeChecks(*checks))) >= 0 && file.commit();
        note->setText(isSaved ? tr("Exported the rules.") : tr("The file cannot be written."));
    });
    std::optional<std::vector<ModelCheck>> result;
    QObject::connect(ok, &QPushButton::clicked, &dialog, [&]() {
        result = read();
        if (result) {
            dialog.accept();
        }
    });
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    return dialog.exec() == QDialog::Accepted ? result : std::nullopt;
}

} // namespace

void DesktopWorkspace::OnCheckRules() {
    if (!RequireBodies()) {
        return;
    }
    auto checks = KeptChecks();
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
            Settings().setValue(ChecksKey(), QString::fromStdString(document::SerializeChecks(checks)));
            check();
        }
    });
    check();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
