#include "rule_files.hpp"

#include "annotation_rules_dialog.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"
#include "spark3d/document/table_file.hpp"
#include "spark3d/mbd/rule_table.hpp"

#include <QByteArray>
#include <QFile>
#include <QRegularExpression>

#include <filesystem>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kSheet = "Annotation Rules";

QString Tr(const char* text) { return AnnotationRulesDialog::tr(text); }

kernel::Result<mbd::RuleSet> ReadTableFile(const QString& file) {
    const auto rows = document::ReadTable(ToPath(file), kSheet);
    return rows ? mbd::RulesFromTable(rows.value) : kernel::Result<mbd::RuleSet>::Failure(rows.error);
}

kernel::Result<mbd::RuleSet> ReadTextFile(const QString& path) {
    using Out = kernel::Result<mbd::RuleSet>;
    constexpr qint64 kMost = qint64{1024} * 1024;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMost) {
        return Out::Failure(Tr("The file cannot be read").toStdString());
    }
    return mbd::ParseRules(file.read(kMost).toStdString());
}

} // namespace

std::optional<mbd::RuleSet> OpenRuleFile(QWidget* parent, QString& problem) {
    const QString file = files::OpenFileName(parent, Tr("Open Rules"), {}, Tr("Annotation Rules (*.json *.xlsx *.csv)"));
    if (file.isEmpty()) {
        return std::nullopt;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        problem = picked.Error();
        return std::nullopt;
    }
    const QString& path = picked.ReadablePath();
    const bool isTable = path.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive);
    auto read = isTable ? ReadTableFile(path) : ReadTextFile(path);
    if (!read) {
        problem = QString::fromStdString(read.error) + QLatin1Char('.');
        return std::nullopt;
    }
    return std::move(read.value);
}

bool SaveRuleFile(QWidget* parent, const mbd::RuleSet& rules, QString& problem) {
    QString name = QString::fromStdString(rules.name);
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("-"));
    const QString json = Tr("Annotation Rules (*.json)");
    const QString excel = Tr("Excel (*.xlsx)");
    QString chosen = json;
    QString file = files::SaveFileName(parent, Tr("Save Rules"), name + QStringLiteral(".json"), document::CanWriteExcel() ? json + QStringLiteral(";;") + excel : json, &chosen);
    if (file.isEmpty()) {
        return false;
    }
    bool isExcel = file.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive);
    if (chosen == excel && !isExcel && !IsFileAddress(file)) {
        file = (file.endsWith(QLatin1String(".json"), Qt::CaseInsensitive) ? file.chopped(5) : file) + QStringLiteral(".xlsx");
        isExcel = true;
    }
    const auto saved = isExcel ? WritePickedFile(file, [&](const std::filesystem::path& path) { return document::WriteTable(mbd::RuleTable(rules), path, kSheet, {mbd::kRuleValueColumn}); })
                               : WritePickedText(file, QByteArray::fromStdString(mbd::Serialize(rules)));
    if (!saved) {
        problem = QString::fromStdString(saved.error) + QLatin1Char('.');
    }
    return static_cast<bool>(saved);
}

} // namespace spark3d::ui::desktop
