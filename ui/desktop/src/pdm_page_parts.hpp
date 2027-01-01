#pragma once

// What the files of the page of Spark Vault share.

#include "pdm_page.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QRandomGenerator>
#include <QString>
#include <QSysInfo>
#include <QTableWidgetItem>

#include <cstdint>
#include <filesystem>
#include <string>

namespace spark3d::ui::desktop::detail {

using namespace services::pdm;

inline constexpr int kIdRole = PdmFolders::kIdRole;

enum Column { kName, kType, kFolder, kVersion, kRevision, kState, kUser, kHere, kTime, kBy, kComment, kNumber };

[[nodiscard]] inline QString Q(const std::string& text) { return QString::fromStdString(text); }

[[nodiscard]] inline QString Q(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }

[[nodiscard]] inline QString When(std::int64_t time) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(time), QLocale::ShortFormat);
}

[[nodiscard]] inline QString CountText(int files) { return files == 1 ? PdmPage::tr("1 file") : PdmPage::tr("%1 files").arg(files); }

[[nodiscard]] inline QString StateText(State state) { return Q(NameOf(state)); }

[[nodiscard]] inline QTableWidgetItem* Cell(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setToolTip(text);
    return item;
}

[[nodiscard]] inline QTableWidgetItem* Number(qint64 value) {
    auto* item = new QTableWidgetItem;
    item->setData(Qt::DisplayRole, value); // Sorts as a number
    item->setTextAlignment(Qt::AlignCenter);
    return item;
}

[[nodiscard]] inline std::string ThisComputer() {
#ifdef Q_OS_ANDROID
    // Every device calls itself localhost there, so this one gets a name of its own.
    auto settings = Settings();
    const QString key = QStringLiteral("pdm/device");
    if (!settings.contains(key)) {
        settings.setValue(key, QStringLiteral("android-%1").arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0')));
    }
    return settings.value(key).toString().toStdString();
#else
    return QSysInfo::machineHostName().toStdString();
#endif
}

[[nodiscard]] inline bool IsCopyOf(const QString& file, const std::filesystem::path& other) {
    return !file.isEmpty() && QFileInfo(file) == QFileInfo(Q(other));
}

} // namespace spark3d::ui::desktop::detail
