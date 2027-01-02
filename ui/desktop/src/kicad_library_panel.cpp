#include "kicad_library_panel.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "settings.hpp"

#include "spark3d/electronics/kicad_libraries.hpp"
#include "spark3d/electronics/kicad_windows.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostNames = 5;

QString Tr(const char* text) {
    return QCoreApplication::translate("KicadLibraries", text);
}

/// What the user has chosen
struct Choice {
    QString folder; // With slashes. Empty without one.
    bool shipped = true;
};

Choice Chosen() {
    const auto settings = Settings();
    return {settings.value(QStringLiteral("kicad/libraryFolder")).toString(), settings.value(QStringLiteral("kicad/shippedLibraries"), true).toBool()};
}

void Keep(const Choice& choice) {
    auto settings = Settings();
    settings.setValue(QStringLiteral("kicad/libraryFolder"), choice.folder);
    settings.setValue(QStringLiteral("kicad/shippedLibraries"), choice.shipped);
}

kernel::Result<electronics::KicadLibraryReport> List(const Choice& choice) {
    electronics::SetKicadLibraryFolder(ToPath(choice.folder));
    return electronics::ListKicadLibraries({electronics::KicadSettingsFolder(),
                                            ToPath(QFileInfo(Settings().fileName()).dir().filePath(QStringLiteral("kicad"))),
                                            choice.shipped ? electronics::ShippedKicadLibraries() : std::filesystem::path(), ToPath(choice.folder)});
}

QString MissingFolder(const Choice& choice) {
    return Tr("The folder with your KiCad libraries is not there now: %1").arg(QDir::toNativeSeparators(choice.folder));
}

QString InWords(const electronics::KicadLibraryReport& report, const Choice& choice) {
    if (choice.folder.isEmpty()) {
        return Tr("Saved. KiCad follows at its next start.");
    }
    QString text = Tr("Libraries from your folder: %1 with symbols, %2 with footprints. KiCad shows them at its next start.")
                       .arg(report.symbols)
                       .arg(report.footprints);
    if (!report.taken.empty()) {
        QStringList names;
        for (const auto& name : report.taken) {
            names << QString::fromStdString(name);
        }
        const auto more = names.size() - kMostNames;
        QString list = names.mid(0, kMostNames).join(QStringLiteral(", "));
        if (more > 0) {
            list += Tr(" and %1 more").arg(more);
        }
        text += QLatin1Char(' ') + Tr("Left out, because KiCad has another library with the same name: %1.").arg(list);
    }
    return text;
}

} // namespace

QString ListKicadLibraries(const std::filesystem::path& cli) {
    if (!electronics::HasLibraryLists(cli)) {
        return {};
    }
    const auto choice = Chosen();
    if (const auto listed = List(choice); !listed) {
        return QString::fromStdString(listed.error) + QLatin1Char('.');
    }
    return choice.folder.isEmpty() || QFileInfo(choice.folder).isDir() ? QString() : MissingFolder(choice);
}

QString RunKicadLibraryPanel(QWidget* parent, const std::filesystem::path& cli) {
    const auto before = Chosen();
    ParameterDialog panel(Tr("KiCad Libraries"), parent);
    auto* shipped = panel.AddCheck(QStringLiteral("shippedLibraries"), Tr("SparkFun and Espressif libraries"), before.shipped);
    auto* folder = panel.AddText(QStringLiteral("libraryFolder"), Tr("Your folder:"), QDir::toNativeSeparators(before.folder));
    folder->setPlaceholderText(Tr("None"));
    auto* browse = panel.AddButton(QStringLiteral("browseLibraries"), Tr("Browse..."));
    QObject::connect(browse, &QPushButton::clicked, folder, [folder]() {
        // The copies of Spark Vault are a good place, because every computer can have them.
        const QString start = folder->text().isEmpty() ? Settings().value(QStringLiteral("pdm/folder")).toString() : folder->text();
        if (const QString picked = files::ExistingDirectory(folder, Tr("Folder with KiCad Libraries"), start); !picked.isEmpty()) {
            folder->setText(QDir::toNativeSeparators(picked));
        }
    });
    panel.AddNote(QStringLiteral("libraryNote"))
        ->setText(Tr("KiCad shows all symbol and footprint libraries of this folder and the folders in it. To have them on "
                     "several computers, keep the folder in Spark Vault or on a shared drive."));
    const auto entered = [shipped, folder]() {
        const QString text = folder->text().trimmed();
        return Choice{text.isEmpty() ? QString() : QDir::cleanPath(QDir::fromNativeSeparators(text)), shipped->isChecked()};
    };
    QString result;
    bool isTried = false;
    panel.SetCheck([&entered, &result, &cli, &isTried]() {
        const auto choice = entered();
        if (!electronics::HasLibraryLists(cli)) {
            return Tr("This needs KiCad 10, which comes with Spark Designer. Your KiCad is older, or has not been started yet.");
        }
        if (!choice.folder.isEmpty() && (QDir::isRelativePath(choice.folder) || !QFileInfo(choice.folder).isDir())) {
            return Tr("This folder does not exist.");
        }
        isTried = true;
        const auto listed = List(choice);
        if (!listed) {
            return QString::fromStdString(listed.error) + QLatin1Char('.');
        }
        if (!choice.folder.isEmpty() && listed.value.symbols + listed.value.footprints == 0 && listed.value.taken.empty()) {
            return Tr("This folder has no libraries of KiCad 6 or newer. They end in .kicad_sym or .pretty.");
        }
        result = InWords(listed.value, choice);
        return QString();
    });
    if (!panel.Run()) {
        if (isTried) {
            List(before);
        }
        return {};
    }
    Keep(entered());
    return result;
}

} // namespace spark3d::ui::desktop
