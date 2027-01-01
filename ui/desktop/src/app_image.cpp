#include "spark3d/ui/desktop/app_image.hpp"

#include "settings.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) { return QCoreApplication::translate("AppImage", text); }

QString EntryPlace(const QString& dataFolder, const QString& package) {
    return dataFolder + QStringLiteral("/applications/") + package + QStringLiteral(".desktop");
}

QString TypesPlace(const QString& dataFolder, const QString& package) {
    return dataFolder + QStringLiteral("/mime/packages/") + package + QStringLiteral(".xml");
}

QString IconPlace(const QString& dataFolder, const QString& package) {
    return dataFolder + QStringLiteral("/icons/hicolor/scalable/apps/") + package + QStringLiteral(".svg");
}

/// The name of the package before the program was renamed. Empty for Spark Vault, which always had its name.
QString EarlierPackage(const QString& package) { return package == QStringLiteral("spark-designer") ? QStringLiteral("spark3d") : QString(); }

bool Write(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

/// Reads all of a file. Null when that is not possible.
QByteArray Read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// In quotes, as the rules for menu entries ask for: first the characters that a shell knows, then the backslashes again.
QString Quoted(const QString& path) {
    QString out;
    for (const QChar c : path) {
        if (QStringLiteral("\"`$\\").contains(c)) {
            out += QLatin1Char('\\');
        }
        out += c;
    }
    out.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('%'), QStringLiteral("%%"));
    return QLatin1Char('"') + out + QLatin1Char('"');
}

/// The first word of a command in a menu entry
QString FirstWord(QString command) {
    command.replace(QStringLiteral("\\\\"), QStringLiteral("\\")).replace(QStringLiteral("%%"), QStringLiteral("%"));
    if (!command.startsWith(QLatin1Char('"'))) {
        return command.section(QLatin1Char(' '), 0, 0);
    }
    QString out;
    for (qsizetype i = 1; i < command.size() && command[i] != QLatin1Char('"'); ++i) {
        if (command[i] == QLatin1Char('\\') && i + 1 < command.size()) {
            ++i;
        }
        out += command[i];
    }
    return out;
}

/// The lists that desktops look into for file types. Without these programs, the desktop makes them later by itself.
void RenewLists(const QString& dataFolder) {
    QProcess::startDetached(QStringLiteral("update-mime-database"), {dataFolder + QStringLiteral("/mime")});
    QProcess::startDetached(QStringLiteral("update-desktop-database"), {dataFolder + QStringLiteral("/applications")});
}

bool IsInstalledToo(const QString& package, const QString& dataFolder) {
    const auto entries = QStandardPaths::locateAll(QStandardPaths::ApplicationsLocation, package + QStringLiteral(".desktop"));
    return std::ranges::any_of(entries, [&](const QString& entry) { return entry != EntryPlace(dataFolder, package); });
}

/// Not the name of the application in Qt, which is still the one from before.
QString ShownName() {
    return EarlierPackage(QGuiApplication::desktopFileName()).isEmpty() ? QCoreApplication::applicationName() : QStringLiteral("Spark Designer");
}

enum class Answer { Add,
                    Later,
                    Never };

Answer AskForMenu(QWidget* parent, bool hasFileTypes) {
    const QString name = ShownName();
    QMessageBox box(QMessageBox::Question, name, Tr("Add %1 to the menu?").arg(name), QMessageBox::NoButton, parent);
    const QString gain = hasFileTypes ? Tr("You then find it among your other programs, and its files open with a double-click.")
                                      : Tr("You then find it among your other programs.");
    box.setInformativeText(gain + QLatin1Char(' ') + Tr("Keep the AppImage file where it is, because the menu starts it from there."));
    auto* add = box.addButton(Tr("Add"), QMessageBox::AcceptRole);
    auto* later = box.addButton(Tr("Not Now"), QMessageBox::RejectRole);
    auto* never = box.addButton(Tr("Don't Ask Again"), QMessageBox::DestructiveRole);
    box.setDefaultButton(add);
    box.setEscapeButton(later);
    box.exec();
    return box.clickedButton() == add ? Answer::Add : box.clickedButton() == never ? Answer::Never
                                                                                   : Answer::Later;
}

} // namespace

QString AppImageOf(const QString& appImage, const QString& appFolder, const QString& programFolder) {
    const QString inside = QDir(appFolder).canonicalPath();
    const QString program = QDir(programFolder).canonicalPath();
    const bool isOwn = !appFolder.isEmpty() && !inside.isEmpty() && (program + QLatin1Char('/')).startsWith(inside + QLatin1Char('/'));
    return isOwn && QFileInfo(appImage).isFile() ? QFileInfo(appImage).absoluteFilePath() : QString();
}

QString OwnAppImage() {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return AppImageOf(qEnvironmentVariable("APPIMAGE"), qEnvironmentVariable("APPDIR"), QCoreApplication::applicationDirPath());
#else
    return {};
#endif
}

QString ProgramFile() {
    const QString appImage = OwnAppImage();
    return appImage.isEmpty() ? QCoreApplication::applicationFilePath() : appImage;
}

QString ProgramOfMenuEntry(const QString& entryFile) {
    const auto lines = QString::fromUtf8(Read(entryFile)).split(QLatin1Char('\n'));
    for (const auto& line : lines) {
        if (line.startsWith(QStringLiteral("Exec="))) {
            return FirstWord(line.mid(5).trimmed());
        }
    }
    return {};
}

QString MenuEntryFor(const QString& entry, const QString& program) {
    QStringList lines = entry.split(QLatin1Char('\n'));
    for (auto& line : lines) {
        if (line.startsWith(QStringLiteral("Exec="))) {
            const QString file = line.endsWith(QStringLiteral(" %f")) ? QStringLiteral(" %f") : QString();
            const QString there = QString(program).replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
            line = QStringLiteral("TryExec=%1\nExec=%2%3").arg(there, Quoted(program), file);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool AddToMenu(const QString& package, const QString& appImage, const QString& share, const QString& dataFolder) {
    const QByteArray entry = Read(EntryPlace(share, package));
    if (entry.isEmpty() || !Write(IconPlace(dataFolder, package), Read(IconPlace(share, package)))) {
        return false;
    }
    if (QFileInfo::exists(TypesPlace(share, package)) && !Write(TypesPlace(dataFolder, package), Read(TypesPlace(share, package)))) {
        return false;
    }
    // Last, because it needs the others.
    if (!Write(EntryPlace(dataFolder, package), MenuEntryFor(QString::fromUtf8(entry), appImage).toUtf8())) {
        return false;
    }
    if (const QString earlier = EarlierPackage(package); !earlier.isEmpty()) {
        for (const auto& place : {EntryPlace(dataFolder, earlier), TypesPlace(dataFolder, earlier), IconPlace(dataFolder, earlier)}) {
            QFile::remove(place);
        }
    }
    return true;
}

void OfferMenuEntry(QWidget* parent) {
    const QString appImage = OwnAppImage();
    const QString package = QGuiApplication::desktopFileName();
    const QString dataFolder = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (appImage.isEmpty() || package.isEmpty() || IsInstalledToo(package, dataFolder)) {
        return;
    }
    const QString share = QDir(qEnvironmentVariable("APPDIR")).filePath(QStringLiteral("share"));
    const QString earlier = EarlierPackage(package);
    const QString neverPlace = QStringLiteral("appImage/neverInMenu/");
    const QString never = neverPlace + package;
    const bool isThere = QFileInfo::exists(EntryPlace(dataFolder, package)) || (!earlier.isEmpty() && QFileInfo::exists(EntryPlace(dataFolder, earlier)));
    const bool isUnwanted = Settings().value(never).toBool() || (!earlier.isEmpty() && Settings().value(neverPlace + earlier).toBool());
    if (isThere ? ProgramOfMenuEntry(EntryPlace(dataFolder, package)) == appImage : isUnwanted) {
        return;
    }
    if (const Answer answer = isThere ? Answer::Add : AskForMenu(parent, QFileInfo::exists(TypesPlace(share, package))); answer != Answer::Add) {
        if (answer == Answer::Never) {
            Settings().setValue(never, true);
        }
        return;
    }
    if (AddToMenu(package, appImage, share, dataFolder)) {
        RenewLists(dataFolder);
    } else if (!isThere) {
        QMessageBox::warning(parent, ShownName(), Tr("The menu entry could not be written to %1.").arg(QDir::toNativeSeparators(dataFolder)));
    }
}

} // namespace spark3d::ui::desktop
