#pragma once

#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace spark3d::ui::shell {

/// The file that the program was started with, for example by a double-click on it. Empty without one.
/// `arguments` starts with the program itself.
inline QString FileToOpen(const QStringList& arguments) {
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString& argument = arguments[i];
        if (argument.isEmpty() || argument.startsWith(QLatin1Char('-'))) {
            continue;
        }
        // Some Linux file managers pass an address instead of a path.
        const QString path = argument.startsWith(QStringLiteral("file://")) ? QUrl(argument).toLocalFile() : argument;
        return QFileInfo(path).absoluteFilePath();
    }
    return {};
}

} // namespace spark3d::ui::shell
