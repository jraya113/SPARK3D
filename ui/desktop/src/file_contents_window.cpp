// The window that lists the documents of one file.
#include "document_address.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::ContainedDocument;

QString Q(const std::string& text) {
    return QString::fromStdString(text);
}

QString NameAt(const std::string& address) {
    return QFileInfo(Q(address)).completeBaseName();
}

std::string FileName(const QString& file) {
    return document::ComponentFileName(ToPath(file));
}

struct Look {
    QString text;
    QString icon;
};

Look LookOf(package::Kind kind) {
    switch (kind) {
    case package::Kind::Assembly: return {DesktopWorkspace::tr("Assembly"), QStringLiteral("assembly")};
    case package::Kind::Drawing: return {DesktopWorkspace::tr("Drawing"), QStringLiteral("new-drawing")};
    case package::Kind::Presentation: return {DesktopWorkspace::tr("Presentation"), QStringLiteral("new-presentation")};
    default: return {DesktopWorkspace::tr("Part"), QStringLiteral("part")};
    }
}

/// The table with its buttons. What a button does is up to the owner, who fills the table again afterwards.
class ContentsTable {
public:
    ContentsTable(QDialog& dialog, QVBoxLayout& layout)
        : table_(new QTableWidget(0, 5, &dialog)) {
        table_->setObjectName(QStringLiteral("fileContentsTable"));
        table_->setHorizontalHeaderLabels({DesktopWorkspace::tr("Name"), DesktopWorkspace::tr("Kind"), DesktopWorkspace::tr("Revision"),
                                           DesktopWorkspace::tr("Used by"), DesktopWorkspace::tr("Linked files")});
        table_->verticalHeader()->hide();
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->horizontalHeader()->setStretchLastSection(true);
        layout.addWidget(table_);
    }

    void Fill(std::vector<ContainedDocument> documents, const std::map<std::string, package::Revision>& revisions) {
        const int row = std::max(0, table_->currentRow());
        documents_ = std::move(documents);
        table_->setRowCount(static_cast<int>(documents_.size()));
        for (int i = 0; i < table_->rowCount(); ++i) {
            const auto& document = documents_[static_cast<std::size_t>(i)];
            const auto look = LookOf(document.kind);
            QStringList users;
            for (const auto& user : document.usedBy) {
                users << NameAt(user);
            }
            QStringList links;
            for (const auto& link : document.links) {
                links << QFileInfo(Q(link)).fileName();
            }
            auto* name = new QTableWidgetItem(MakeCadIcon(look.icon, 16), Q(document.name));
            table_->setItem(i, 0, name);
            table_->setItem(i, 1, new QTableWidgetItem(look.text));
            const auto revision = revisions.find(document.inside);
            table_->setItem(i, 2, revision == revisions.end() ? new QTableWidgetItem() : RevisionItem(revision->second));
            table_->setItem(i, 3, new QTableWidgetItem(users.join(QStringLiteral(", "))));
            table_->setItem(i, 4, new QTableWidgetItem(links.join(QStringLiteral(", "))));
        }
        table_->resizeColumnsToContents();
        table_->selectRow(std::min(row, table_->rowCount() - 1));
    }

    [[nodiscard]] const ContainedDocument* Chosen() const {
        const auto row = static_cast<std::size_t>(std::max(0, table_->currentRow()));
        return row < documents_.size() ? &documents_[row] : nullptr;
    }
    [[nodiscard]] bool HasLinks() const {
        return std::any_of(documents_.begin(), documents_.end(), [](const auto& each) { return !each.links.empty(); });
    }
    [[nodiscard]] QTableWidget* Widget() const { return table_; }

private:
    static QTableWidgetItem* RevisionItem(const package::Revision& revision) {
        const auto tip = [&]() {
            if (revision.released.empty()) {
                return DesktopWorkspace::tr("Not released yet");
            }
            return revision.isChanged ? DesktopWorkspace::tr("In work. Released before: revision %1").arg(Q(revision.released)) : DesktopWorkspace::tr("Released");
        }();
        const bool isInWork = revision.isChanged && !revision.now.empty();
        auto* item = new QTableWidgetItem(isInWork ? DesktopWorkspace::tr("%1, in work").arg(Q(revision.now)) : Q(revision.now));
        item->setToolTip(tip);
        return item;
    }

    QTableWidget* table_;
    std::vector<ContainedDocument> documents_;
};

/// Asks for another name. Nothing when it stays.
std::optional<QString> AskForName(QWidget* parent, const ContainedDocument& document) {
    bool chosen = false;
    const QString name = QInputDialog::getText(parent, DesktopWorkspace::tr("Rename"), DesktopWorkspace::tr("Name:"), QLineEdit::Normal, Q(document.name), &chosen).trimmed();
    return chosen && !name.isEmpty() && name != Q(document.name) ? std::optional(name) : std::nullopt;
}

} // namespace

void DesktopWorkspace::FileContents::Show() {
    auto& w = workspace_;
    if (w.documentPath_.isEmpty()) {
        w.Refuse(tr("Save the document first. Its file can then hold parts, assemblies, drawings and presentations."));
        return;
    }
    const QString file = CorePath(FileWith(w.documentPath_)); // The addresses in the list are in the copy too.
    QDialog dialog(&w);
    dialog.setObjectName(QStringLiteral("fileContentsWindow"));
    dialog.setWindowTitle(tr("Contents of %1").arg(QFileInfo(file).fileName()));
    dialog.resize(720, 380);
    auto* layout = new QVBoxLayout(&dialog);
    ContentsTable table(dialog, *layout);
    auto* note = new QLabel(&dialog);
    note->setObjectName(QStringLiteral("fileContentsNote"));
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    const auto fill = [&]() {
        auto contents = document::ListContents(FileName(file));
        note->setText(contents ? QString() : Q(contents.error));
        table.Fill(std::move(contents.value), package::RevisionsIn(package::FileOf(ToPath(file))));
    };
    const auto add = [&](const char* name, const QString& text, const QString& tip, const std::function<QString(const ContainedDocument&)>& run) {
        auto* button = buttons->addButton(text, QDialogButtonBox::ActionRole);
        button->setObjectName(QLatin1String(name));
        button->setToolTip(tip);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, &dialog, [&, run]() {
            const auto* found = table.Chosen();
            if (!found) {
                return;
            }
            const auto chosen = *found; // The table is filled again.
            const QString problem = run(chosen);
            fill();
            if (!problem.isEmpty()) {
                note->setText(problem);
            }
        });
        return button;
    };
    QString toOpen;
    const auto open = [&](const ContainedDocument& chosen) {
        toOpen = Q(chosen.file);
        dialog.accept();
        return QString();
    };
    add("openContained", tr("Open"), tr("Shows the document in its own tab"), open)->setDefault(true);
    add("renameContained", tr("Rename..."), tr("Gives the document another name. The others still find it"),
        [&](const ContainedDocument& chosen) { return Rename(&dialog, chosen); });
    add("deleteContained", tr("Delete"), tr("Takes the document out of the file"), [&](const ContainedDocument& chosen) { return Delete(&dialog, chosen); });
    add("exportContained", tr("Own File..."), tr("Saves the document as a file of its own"), [&](const ContainedDocument& chosen) { return SaveOwn(&dialog, chosen); });
    add("releaseContained", tr("Release..."), tr("Keeps the revision of what is chosen. The next change to it starts a new one"),
        [&](const ContainedDocument& chosen) { return Release(&dialog, chosen); });
    auto* pack = add("packLinks", tr("Take In Linked Files"), tr("Copies all files that this one links into it, so that it can be sent alone"),
                     [&](const ContainedDocument&) { return TakeIn(file); });
    connect(table.Widget(), &QTableWidget::cellDoubleClicked, &dialog, [&]() {
        if (const auto* chosen = table.Chosen()) {
            open(*chosen);
        }
    });
    fill();
    pack->setEnabled(table.HasLinks());
    dialog.exec();
    if (!toOpen.isEmpty()) {
        w.OpenInTab(toOpen);
    }
}

QString DesktopWorkspace::FileContents::Prepare(QWidget* parent, const QString& file) const {
    if (!OpenIn(file, true).isEmpty()) {
        const auto answer = QMessageBox::question(parent, tr("File Contents"), tr("Save the changes to the open documents of this file first?"),
                                                  QMessageBox::Save | QMessageBox::Cancel);
        if (answer != QMessageBox::Save) {
            return tr("Nothing was changed.");
        }
        if (!SaveOthers() || (workspace_.IsModified() && !workspace_.OnSave())) {
            return tr("The open documents could not be saved, so nothing was changed.");
        }
    }
    return MayChange(file) ? QString() : tr("The file may not be changed now.");
}

QString DesktopWorkspace::FileContents::Rename(QWidget* parent, const ContainedDocument& chosen) const {
    if (chosen.inside.empty()) {
        return tr("This document has the name of the file. Use Save As to give the file another name.");
    }
    const auto name = AskForName(parent, chosen);
    if (!name) {
        return {};
    }
    if (const QString problem = Prepare(parent, Q(chosen.file)); !problem.isEmpty()) {
        return problem;
    }
    const auto renamed = Change<std::string>(Q(chosen.file), [&](const std::string& path) { return document::RenameInFile(path, name->toStdString()); });
    if (!renamed) {
        return Q(renamed.error);
    }
    workspace_.MoveOpenFile(Q(chosen.file), Q(renamed.value));
    return {};
}

QString DesktopWorkspace::FileContents::Delete(QWidget* parent, const ContainedDocument& chosen) const {
    if (chosen.inside.empty()) {
        return tr("This is the main document of the file, so it cannot be deleted here.");
    }
    if (workspace_.DocumentAt(Q(chosen.file))) {
        return tr("%1 is open. Close it first.").arg(Q(chosen.name));
    }
    // An open assembly can use it although its saved state does not.
    if (const QString problem = Prepare(parent, Q(chosen.file)); !problem.isEmpty()) {
        return problem;
    }
    if (const auto can = document::CanRemoveFromFile(chosen.file); !can) {
        return Q(can.error) + QLatin1Char('.');
    }
    if (QMessageBox::question(parent, tr("Delete"), tr("Delete %1 from the file? This cannot be undone.").arg(Q(chosen.name)),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return {};
    }
    const auto removed = Remove(Q(chosen.file));
    return removed ? QString() : Q(removed.error) + QLatin1Char('.');
}

QString DesktopWorkspace::FileContents::SaveOwn(QWidget* parent, const ContainedDocument& chosen) const {
    using package::OwnFile;
    if (chosen.inside.empty()) {
        return tr("This is the main document of the file. Use Save As to make a copy of the whole file.");
    }
    if (const QString problem = Prepare(parent, Q(chosen.file)); !problem.isEmpty()) {
        return problem;
    }
    const auto kind = chosen.kind == package::Kind::Drawing        ? OwnFile::Drawing
                      : chosen.kind == package::Kind::Presentation ? OwnFile::Presentation
                      : chosen.kind == package::Kind::Assembly     ? OwnFile::Assembly
                                                                   : OwnFile::Part;
    const QString file = AskWhereToSave(parent, tr("Own File"), FolderToSuggest(Q(chosen.file)) + Q(chosen.name) + EndingOfNew(), kind);
    if (file.isEmpty()) {
        return {};
    }
    if (!OpenIn(file, false).isEmpty()) {
        return tr("%1 is open. Close it first, or choose another name.").arg(QFileInfo(file).fileName());
    }
    if (!MayChange(file)) {
        return {};
    }
    bool moves = false;
    if (!chosen.usedBy.empty() && CoreCanOpen(file)) { // On a tablet, the others could not read it where it is.
        QMessageBox box(QMessageBox::Question, tr("Own File"), tr("Should this file use %1 from now on?").arg(QFileInfo(file).fileName()),
                        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, parent);
        box.setObjectName(QStringLiteral("useOwnFile"));
        box.setInformativeText(tr("Choose Yes for a part that other assemblies use too. It is then linked and has its own revision. "
                                  "With No, the new file is only a copy."));
        const int answer = box.exec();
        if (answer == QMessageBox::Cancel) {
            return {};
        }
        moves = answer == QMessageBox::Yes;
    }
    const auto done = moves ? Change<document::CopiedDocuments>(Q(chosen.file), [&](const std::string& path) { return document::MoveOut(path, FileName(file)); })
                            : Change<document::CopiedDocuments>(file, [&](const std::string& path) { return document::CopyOut(chosen.file, path); });
    if (!done) {
        return Q(done.error);
    }
    if (moves) {
        workspace_.MoveOpenFile(Q(chosen.file), Q(FileName(file)));
    }
    return tr("Saved %1.").arg(NameWithEnding(file));
}

QString DesktopWorkspace::FileContents::TakeIn(const QString& file) const {
    if (const QString problem = Prepare(&workspace_, file); !problem.isEmpty()) {
        return problem;
    }
    const auto packed = Change<document::CopiedDocuments>(file, [](const std::string& path) { return document::PackLinks(path); });
    if (!packed) {
        return Q(packed.error);
    }
    for (const auto& path : packed.value.places.empty() ? QStringList() : OpenIn(file, false)) {
        // The file has the new links now.
        workspace_.WithDocument(workspace_.DocumentAt(path), [&]() { return workspace_.ReadDocument(path, nullptr); });
    }
    QStringList missing;
    for (const auto& each : packed.value.missing) {
        missing << QFileInfo(Q(each)).fileName();
    }
    return missing.isEmpty() ? tr("The file holds everything it needs now.") : tr("These files were not found, so they are still linked: %1.").arg(missing.join(QStringLiteral(", ")));
}

} // namespace spark3d::ui::desktop
