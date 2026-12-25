#include "recorded_video.hpp"

#include <QDirIterator>
#include <QFile>
#include <QStringList>

namespace spark3d::ui::help {

std::optional<RecordedVideo> FindRecordedVideo(const QString& number) {
    QFile list(QStringLiteral(":/spark3d/ui/help/videos.csv"));
    if (!list.open(QIODevice::ReadOnly)) {
        return {};
    }
    // Number;Title;Address. No title has a semicolon.
    for (const auto& line : QString::fromUtf8(list.readAll()).split(QLatin1Char('\n'))) {
        const auto cells = line.trimmed().split(QLatin1Char(';'));
        if (cells.size() == 3 && cells[0] == number) {
            return RecordedVideo{cells[0], cells[1], QUrl(cells[2])};
        }
    }
    return {};
}

QString FindVideoFile(const QString& folder, const QString& number) {
    if (folder.isEmpty() || number.isEmpty()) {
        return {};
    }
    for (const auto& ending : {QStringLiteral(" *.html"), QStringLiteral(" *.mp4")}) {
        QDirIterator files(folder, {number + ending}, QDir::Files, QDirIterator::Subdirectories);
        if (files.hasNext()) {
            return files.next();
        }
    }
    return {};
}

} // namespace spark3d::ui::help