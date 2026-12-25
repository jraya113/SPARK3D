#include "own_files.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMessageBox>

#include <initializer_list>
#include <string_view>

namespace spark3d::ui::desktop {

using package::OwnFile;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("OwnFiles", text);
}

QString Q(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString Patterns(std::initializer_list<std::string_view> endings) {
    QStringList out;
    for (const auto ending : endings) {
        const QString pattern = QLatin1Char('*') + Q(ending);
        out << pattern;
#ifdef Q_OS_LINUX
        if (pattern.toLower() != pattern) { // The file windows of some desktops tell them apart.
            out << pattern.toLower();
        }
#endif
    }
    return out.join(QLatin1Char(' '));
}

QString FilterOfNew(OwnFile kind) {
    const QString pattern = Patterns({EndingOfNew(kind).toStdString()});
    switch (kind) {
    case OwnFile::Assembly: return Tr("SPARK3D Assemblies (%1)").arg(pattern);
    case OwnFile::Drawing: return Tr("SPARK3D Drawings (%1)").arg(pattern);
    case OwnFile::Presentation: return Tr("SPARK3D Presentations (%1)").arg(pattern);
    default: return Tr("SPARK3D Parts (%1)").arg(pattern);
    }
}

} // namespace

OwnFile OwnFileOf(const QString& file) {
    return package::OwnFileOf(file.toStdString());
}

bool IsModelFile(const QString& file) {
    return package::IsModel(OwnFileOf(file));
}

QString EndingOfNew(OwnFile kind) {
    switch (kind) {
    case OwnFile::Assembly: return Q(package::kAssemblyEnding);
    case OwnFile::Drawing: return Q(package::kDrawingEnding);
    case OwnFile::Presentation: return Q(package::kPresentationEnding);
    default: return Q(package::kPartEnding);
    }
}

QString PresentFile(const QString& file) {
    return package::HasOldEnding(file.toStdString()) ? QString::fromStdU16String(package::PresentFile(ToPath(file)).generic_u16string()) : file;
}

QString ModelPatterns() {
    return Patterns({package::kPartEnding, package::kAssemblyEnding, package::kOldModelEnding});
}

QString DrawingPatterns() {
    return Patterns({package::kDrawingEnding, package::kOldDrawingEnding});
}

QString PresentationPatterns() {
    return Patterns({package::kPresentationEnding, package::kOldPresentationEnding});
}

QString ModelFilter() {
    return Tr("SPARK3D Parts and Assemblies (%1)").arg(ModelPatterns());
}

QString WithEndingOfNew(const QString& name, OwnFile kind) {
    const QString base = OwnFileOf(name) == OwnFile::None ? name : name.left(name.lastIndexOf(QLatin1Char('.')));
    return base + EndingOfNew(kind);
}

QString AskWhereToSave(QWidget* parent, const QString& title, const QString& suggestion, OwnFile kind) {
    const auto isAddress = [](const QString& file) { return file.contains(QStringLiteral("://")); }; // On a tablet
    const QString start = isAddress(suggestion) ? suggestion : WithEndingOfNew(suggestion, kind);
    files::Dialog dialog(parent, title, start, FilterOfNew(kind));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    // The dialog adds the ending itself, so that it can ask before replacing that very file.
    dialog.setDefaultSuffix(EndingOfNew(kind).mid(1));
    dialog.selectFile(start);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return {};
    }
    const QString file = dialog.selectedFiles().front();
    const auto typed = OwnFileOf(file);
    const bool isNewEnding = file.endsWith(EndingOfNew(kind), Qt::CaseInsensitive);
    const bool fits = typed == kind || (typed == OwnFile::Model && package::IsModel(kind));
    if (isAddress(file) || isNewEnding || (fits && QFileInfo::exists(file))) {
        return file;
    }
    const QString named = WithEndingOfNew(file, kind);
    if (QFileInfo::exists(named) && // The dialog asked about another name.
        QMessageBox::question(parent, title, Tr("%1 already exists. Do you want to replace it?").arg(QFileInfo(named).fileName())) != QMessageBox::Yes) {
        return {};
    }
    return named;
}

} // namespace spark3d::ui::desktop
