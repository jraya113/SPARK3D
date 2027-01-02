#include "spark_programs.hpp"

#include "own_files.hpp"
#include "settings.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/instruction_program.hpp"
#include "spark3d/ui/desktop/app_image.hpp"
#include "spark3d/ui/desktop/open_handover.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace spark3d::ui::programs {

using desktop::Settings;
using package::OwnFile;

namespace {

constexpr const char* kInstructionEnding = "winst"; // The only files that Instructor writes
constexpr const char* kBuildingEnding = "ifc";

/// Of files from other programs. A test compares them with what SPARK3D offers to open.
const QStringList& SharedEndings() {
    static const QStringList kEndings{QStringLiteral("step"), QStringLiteral("stp"),  QStringLiteral("iges"),
                                      QStringLiteral("igs"),  QStringLiteral("brep"), QStringLiteral("brp")};
    return kEndings;
}

const QStringList& Spark3dEndings() {
    static const QStringList kEndings{QStringLiteral("3mf"), QStringLiteral("glb"), QStringLiteral("gltf"), QStringLiteral("ipt"),
                                      QStringLiteral("kicad_pcb"), QStringLiteral("obj"), QStringLiteral("ork"), QStringLiteral("ply"),
                                      QStringLiteral("sldprt"), QStringLiteral("stl")};
    return kEndings;
}

QString KeyOf(Program program) {
    switch (program) {
    case Program::Spark3d: return QStringLiteral("vaultApp/spark3dProgram");
    case Program::SparkBuild: return QStringLiteral("vaultApp/sparkBuildProgram");
    case Program::Instructor: break;
    }
    return QStringLiteral("vaultApp/instructorProgram");
}

QString IfThere(const QString& path) {
    const QFileInfo info(path);
    return !path.isEmpty() && info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
}

#ifndef Q_OS_WIN
/// How the packages of a program for Linux are called, the newest name first, and which names its AppImages have
struct LinuxPackage {
    QStringList names;
    QStringList appImages;
};

LinuxPackage PackageOf(Program program) {
    if (program == Program::SparkBuild) {
        return {{QStringLiteral("spark-build")}, {QStringLiteral("Spark-Build-*.AppImage")}};
    }
    return {{QStringLiteral("spark-designer"), QStringLiteral("spark3d")}, {QStringLiteral("Spark-Designer-*.AppImage"), QStringLiteral("SPARK3D-*.AppImage")}};
}

/// The AppImage that the menu starts, then those in the folder of this program's own AppImage, the newest first
QStringList SparkAppImages(const LinuxPackage& package) {
    QStringList files;
    for (const auto& name : package.names) {
        const QString entry = QStandardPaths::locate(QStandardPaths::ApplicationsLocation, name + QStringLiteral(".desktop"));
        if (const QString program = desktop::ProgramOfMenuEntry(entry); program.endsWith(QStringLiteral(".AppImage"))) {
            files << program;
        }
    }
    if (const QString own = desktop::OwnAppImage(); !own.isEmpty()) {
        const auto beside = QFileInfo(own).dir().entryInfoList(package.appImages, QDir::Files, QDir::Time);
        for (const auto& file : beside) {
            files << file.absoluteFilePath();
        }
    }
    return files;
}
#endif

/// Where the setup of the program put it.
QStringList PlacesOf(Program program, const QString& name) {
    QStringList places;
#ifdef Q_OS_WIN
    for (const auto* root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        const QSettings key(QStringLiteral("%1\\Software\\Classes\\Applications\\%2\\shell\\open\\command").arg(QLatin1String(root), name),
                            QSettings::NativeFormat);
        places << ProgramInCommand(key.value(QStringLiteral(".")).toString());
    }
    Q_UNUSED(program);
#else
    if (program != Program::Instructor) {
        const auto package = PackageOf(program);
        for (const auto& folder : package.names) {
            places << QStringLiteral("/opt/%1/bin/%2").arg(folder, name);
        }
        places << SparkAppImages(package);
    }
#endif
    return places;
}

} // namespace

QString NameOf(Program program) {
    switch (program) {
    case Program::Spark3d: return QStringLiteral("Spark Designer");
    case Program::SparkBuild: return QStringLiteral("Spark Build");
    case Program::Instructor: break;
    }
    return QString::fromLatin1(package::kInstructionProgram);
}

std::vector<Program> ProgramsFor(const QString& file) {
    const QString ending = QFileInfo(file).suffix().toLower();
    if (ending == QLatin1String(kInstructionEnding)) {
        return {Program::Instructor};
    }
    if (ending == QLatin1String(kBuildingEnding)) {
        return {Program::SparkBuild, Program::Spark3d};
    }
    const OwnFile own = desktop::OwnFileOf(file);
    if (own == OwnFile::Drawing || Spark3dEndings().contains(ending)) {
        return {Program::Spark3d, Program::SparkBuild};
    }
    if (own != OwnFile::None || SharedEndings().contains(ending)) {
        return {Program::Spark3d, Program::SparkBuild, Program::Instructor};
    }
    return {};
}

QStringList FileNamesOf(Program program) {
    QStringList names;
    switch (program) {
    case Program::Spark3d: // It was called SPARK3D until v0.8.0-review.15, and may still be there as that.
        names << QStringLiteral("SparkDesigner") << QStringLiteral("spark-designer") << QStringLiteral("SPARK3D") << QStringLiteral("spark3d");
        break;
    case Program::SparkBuild: names << QStringLiteral("SparkBuild") << QStringLiteral("spark-build"); break;
    case Program::Instructor:
        for (const auto* name : {package::kInstructionProgram, package::kEarlierInstructionProgram}) {
            const QString file = QString::fromLatin1(name).remove(QLatin1Char(' '));
            // The second one is for the shop floor and only shows files.
            names << file + QStringLiteral("Author") << file + QStringLiteral("Operator");
        }
        break;
    }
#ifdef Q_OS_WIN
    QStringList files;
    for (const auto& name : names) {
        files << name + QStringLiteral(".exe");
    }
    return files;
#else
    return names;
#endif
}

QString FindProgram(Program program) {
    if (const QString chosen = IfThere(Settings().value(KeyOf(program)).toString()); !chosen.isEmpty()) {
        return chosen;
    }
    for (const auto& name : FileNamesOf(program)) {
        QStringList places{QDir(QCoreApplication::applicationDirPath()).filePath(name)};
        places << PlacesOf(program, name) << QStandardPaths::findExecutable(name);
        for (const auto& place : places) {
            if (const QString found = IfThere(place); !found.isEmpty()) {
                return found;
            }
        }
    }
    return {};
}

void RememberProgram(Program program, const QString& path) {
    if (path.isEmpty()) {
        Settings().remove(KeyOf(program));
    } else {
        Settings().setValue(KeyOf(program), path);
    }
}

QString ProgramInCommand(const QString& command) {
    const QString text = command.trimmed();
    if (text.startsWith(QLatin1Char('"'))) {
        const auto end = text.indexOf(QLatin1Char('"'), 1);
        return end < 0 ? QString() : text.mid(1, end - 1);
    }
    return text.section(QLatin1Char(' '), 0, 0);
}

bool StartProgram(const QString& program, const QString& file) {
    if (desktop::OpenInRunning(program, file, desktop::OpenPlace(program))) {
        return true;
    }
    return QProcess::startDetached(program, {QDir::toNativeSeparators(file)}, QFileInfo(program).absolutePath());
}

} // namespace spark3d::ui::programs
