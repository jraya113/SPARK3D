#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "parameter_units.hpp"
#include "picked_file.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTemporaryDir>
#include <QTimer>

#include <string>
#include <tuple>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kSettleMs = 400; // Spreadsheet programs write a file in several steps.
constexpr int kBusyMs = 1000;

/// Nothing when the file cannot be read right now.
std::optional<QByteArray> Contents(const QString& name) {
    picked::File file(name);
    return file.open(QIODevice::ReadOnly) ? std::optional(file.readAll()) : std::nullopt;
}

/// Reads the content instead of the file itself, which may be a document of another Android app
/// or change in the meantime.
kernel::Result<std::vector<document::ParameterInput>> ReadContents(const QByteArray& content, const QString& name) {
    using Out = kernel::Result<std::vector<document::ParameterInput>>;
    const QTemporaryDir folder;
    // Files that start with "PK" are Excel files, whatever they are called.
    const bool isExcel = content.startsWith("PK") || name.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive);
    QFile copy(folder.filePath(isExcel ? QStringLiteral("sheet.xlsx") : QStringLiteral("sheet.csv")));
    if (!folder.isValid() || !copy.open(QIODevice::WriteOnly) || copy.write(content) != content.size()) {
        return Out::Failure("The file cannot be read");
    }
    copy.close();
    return document::ReadParameterSheet(ToPath(copy.fileName()));
}

} // namespace

QString DesktopWorkspace::SheetBeside(const QString& document) const {
    if (sheetPath_.isEmpty()) {
        return {};
    }
    const QString place = QDir(FolderWith(document)).relativeFilePath(sheetPath_);
    return QDir::isRelativePath(place) && !place.startsWith(QLatin1String("..")) && !place.contains(QLatin1Char(':')) ? place
                                                                                                                      : QString();
}

void DesktopWorkspace::SetSheet(const QString& file) {
    sheetPath_ = file;
    sheetContent_.clear();
    sheetNames_.clear();
    WatchSheet();
}

void DesktopWorkspace::WatchSheet() {
    if (!sheetWatcher_) {
        sheetTimer_ = new QTimer(this);
        sheetTimer_->setSingleShot(true);
        connect(sheetTimer_, &QTimer::timeout, this, &DesktopWorkspace::UpdateFromChangedSheet);
        sheetWatcher_ = new QFileSystemWatcher(this);
        const auto wait = [this]() { sheetTimer_->start(kSettleMs); };
        connect(sheetWatcher_, &QFileSystemWatcher::fileChanged, this, wait);
        connect(sheetWatcher_, &QFileSystemWatcher::directoryChanged, this, wait);
    }
    sheetTimer_->stop();
    if (const auto watched = sheetWatcher_->files() + sheetWatcher_->directories(); !watched.isEmpty()) {
        sheetWatcher_->removePaths(watched);
    }
    if (!sheetPath_.isEmpty()) {
        // Excel replaces the file when it saves, which ends the watch on the file but not on its folder.
        sheetWatcher_->addPath(QFileInfo(sheetPath_).absolutePath());
        sheetWatcher_->addPath(sheetPath_);
    }
}

void DesktopWorkspace::OnLinkSheet() {
    const QString filter = document::CanUseExcelFiles() ? tr("Spreadsheets (*.xlsx *.csv)") : tr("CSV Files (*.csv)");
    const QString file = files::OpenFileName(this, tr("Link Spreadsheet"), FolderWith(documentPath_), filter);
    if (file.isEmpty()) {
        return;
    }
    const auto before = std::tuple(sheetPath_, sheetContent_, sheetNames_);
    SetSheet(file);
    if (!UpdateFromSheet()) {
        SetSheet(std::get<0>(before)); // Goes on with the one that was linked, if any
        std::tie(sheetPath_, sheetContent_, sheetNames_) = before;
    }
    UpdateDocumentTitle();
}

void DesktopWorkspace::OnUnlinkSheet() {
    SetSheet({});
    UpdateDocumentTitle();
    emit StatusMessage(tr("The spreadsheet is no longer linked. The parameters keep their values."));
}

void DesktopWorkspace::OnSaveSheet() {
    const QString suffix = document::CanUseExcelFiles() ? QStringLiteral("xlsx") : QStringLiteral("csv");
    const QString filter = document::CanUseExcelFiles() ? tr("Excel Files (*.xlsx);;CSV Files (*.csv)") : tr("CSV Files (*.csv)");
    const QString name = documentName_ + tr(" Parameters") + QLatin1Char('.') + suffix;
    files::Dialog dialog(this, tr("Save as Spreadsheet"), FolderWith(documentPath_), filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.SetEnding(suffix);
    connect(&dialog, &QFileDialog::filterSelected, &dialog, [&dialog](const QString& chosen) {
        dialog.SetEnding(chosen.contains(QLatin1String("*.csv")) ? QStringLiteral("csv") : QStringLiteral("xlsx"));
    });
    dialog.selectFile(name);
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().front();
    const auto written = WritePickedFile(file, [this](const std::filesystem::path& path) {
        return document::WriteParameterSheet(session_.ListGlobalParameters(), path);
    });
    if (!written) {
        Refuse(QString::fromStdString(written.error));
        return;
    }
    ClearError();
    emit StatusMessage(tr("Saved %1. Link it to change the parameters there.").arg(NameWithEnding(file)));
}

bool DesktopWorkspace::UpdateFromSheet() {
    const QString name = QFileInfo(sheetPath_).fileName();
    const auto content = Contents(sheetPath_);
    if (!content) {
        Refuse(tr("%1 cannot be read. The parameters keep their values.").arg(name));
        return false;
    }
    sheetContent_ = *content;
    const auto refuse = [&](const std::string& reason) {
        Refuse(tr("%1 was not used. %2.").arg(name, QString::fromStdString(reason)));
        return false;
    };
    const auto read = ReadContents(*content, sheetPath_);
    if (!read) {
        return refuse(read.error);
    }
    const auto changed = document::ChangedParameters(session_.ListGlobalParameters(), read.value);
    if (!changed.empty()) {
        if (const auto result = session_.SetGlobalParameters(changed); !result.ok) {
            return refuse(result.error);
        }
    }
    sheetNames_.clear();
    for (const auto& parameter : read.value) {
        sheetNames_.insert(QString::fromStdString(parameter.name).toLower().toStdString());
    }
    ClearError();
    if (changed.empty()) {
        emit StatusMessage(tr("The parameters already match %1.").arg(name));
        return true;
    }
    emit DocumentMutated();
    QStringList values;
    const ParameterUnits units(session_);
    for (const auto& parameter : changed) {
        values << QString::fromStdString(parameter.name) + QStringLiteral(" = ") +
                      units.Shown(parameter.expression, units.KindOf(parameter.name));
    }
    constexpr qsizetype kShown = 4;
    const auto more = values.size() - kShown;
    emit StatusMessage(tr("Updated from %1: %2").arg(name, values.mid(0, kShown).join(QStringLiteral(", "))) +
                       (more > 0 ? tr(" and %1 more").arg(more) : QString()));
    return true;
}

void DesktopWorkspace::UpdateFromChangedSheet() {
    if (sheetPath_.isEmpty()) {
        return;
    }
    if (ParameterDialog::Current() || inSketch_ || !session_.EditedFeatureId().empty()) {
        sheetTimer_->start(kBusyMs); // An open command has to end first.
        return;
    }
    if (!sheetWatcher_->files().contains(sheetPath_)) {
        sheetWatcher_->addPath(sheetPath_);
    }
    const auto content = Contents(sheetPath_);
    if (content && *content != sheetContent_) {
        UpdateFromSheet();
    } else if (!content && QFile::exists(sheetPath_)) {
        sheetTimer_->start(kBusyMs); // The spreadsheet program still has it locked.
    }
}

} // namespace spark3d::ui::desktop
