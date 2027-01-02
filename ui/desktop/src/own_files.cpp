#include "own_files.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"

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
    const QString pattern = Patterns({package::kEnding});
    switch (kind) {
    case OwnFile::Assembly: return Tr("Spark Designer Assemblies (%1)").arg(pattern);
    case OwnFile::Drawing: return Tr("Spark Designer Drawings (%1)").arg(pattern);
    case OwnFile::Presentation: return Tr("Spark Designer Presentations (%1)").arg(pattern);
    default: return Tr("Spark Designer Parts (%1)").arg(pattern);
    }
}

/// The same kind, where a part can become an assembly.
bool IsAlike(OwnFile one, OwnFile other) {
    return one == other || (package::IsModel(one) && package::IsModel(other));
}

} // namespace

OwnFile OwnFileOf(const QString& file) {
    return IsFileAddress(file) ? package::OwnFileOf(file.toStdString()) : package::OwnFileAt(ToPath(file));
}

bool IsModelFile(const QString& file) {
    return package::IsModel(OwnFileOf(file));
}

QString EndingOfNew() {
    return Q(package::kEnding);
}

QString NewNameFor(const QString& file, OwnFile kind) {
    const QString plain = WithEndingOfNew(file);
    if (!QFileInfo::exists(plain)) {
        return plain;
    }
    if (package::OwnFileOf(file.toStdString()) == OwnFile::Model && IsModelFile(plain)) {
        return {}; // Links to the old name could mean the part or the assembly.
    }
    const QString base = plain.left(plain.size() - EndingOfNew().size());
    const QString named = Q(package::NameWithKind(base.toStdString(), kind)) + EndingOfNew();
    return QFileInfo::exists(named) ? QString() : named;
}

QString PresentFile(const QString& file) {
    return package::HasOldEnding(file.toStdString()) ? QString::fromStdU16String(package::PresentFile(ToPath(file)).generic_u16string()) : file;
}

QString ModelPatterns() {
    return Patterns({package::kEnding, package::kFormerAssemblyEnding, package::kOldModelEnding});
}

QString DrawingPatterns() {
    return Patterns({package::kEnding, package::kFormerDrawingEnding, package::kOldDrawingEnding});
}

QString PresentationPatterns() {
    return Patterns({package::kEnding, package::kFormerPresentationEnding, package::kOldPresentationEnding});
}

QString ModelFilter() {
    return Tr("Spark Designer Parts and Assemblies (%1)").arg(ModelPatterns());
}

QString WithEndingOfNew(const QString& name) {
    const bool isOwn = package::OwnFileOf(name.toStdString()) != OwnFile::None;
    return (isOwn ? name.left(name.lastIndexOf(QLatin1Char('.'))) : name) + EndingOfNew();
}

QString AskWhereToSave(QWidget* parent, const QString& title, const QString& suggestion, OwnFile kind) {
    QString start = WithEndingOfNew(IsFileAddress(suggestion) ? Q(package::WithEndingLast(ShownFile(suggestion).toStdString())) : suggestion);
    if (QFileInfo::exists(start) && !IsAlike(OwnFileOf(start), kind)) {
        start = Q(package::NameWithKind(start.left(start.size() - EndingOfNew().size()).toStdString(), kind)) + EndingOfNew();
    }
    files::Dialog dialog(parent, title, start, FilterOfNew(kind));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.SetEnding(EndingOfNew().mid(1));
    dialog.selectFile(start);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return {};
    }
    const QString file = dialog.selectedFiles().front();
    const auto typed = OwnFileOf(file);
    const bool isNewEnding = file.endsWith(EndingOfNew(), Qt::CaseInsensitive);
    if (IsFileAddress(file) || isNewEnding || (IsAlike(typed, kind) && QFileInfo::exists(file))) {
        return file;
    }
    const QString named = WithEndingOfNew(file);
    if (QFileInfo::exists(named) && // The dialog asked about another name.
        QMessageBox::question(parent, title, Tr("%1 already exists. Do you want to replace it?").arg(QFileInfo(named).fileName())) != QMessageBox::Yes) {
        return {};
    }
    return named;
}

} // namespace spark3d::ui::desktop
