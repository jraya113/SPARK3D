#pragma once

#include "file_path.hpp"
#include "picked_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QString>
#include <QStringList>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// What can be done with a file that holds more than one document: parts, assemblies, drawings and presentations.
class DesktopWorkspace::FileContents {
public:
    explicit FileContents(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// The window that lists the documents of the shown file, see file_contents_window.cpp.
    void Show();

    /// Asks for a part or an assembly: one of the file that holds `beside`, or of another file, which can hold several too.
    /// Empty when the user changed their mind.
    [[nodiscard]] QString AskForModel(const QString& title, const QString& beside) const;

    /// Where a part that is placed in the shown document is read from. Asks whether its file goes into the file of the
    /// document or stays linked. Nothing when the user changed their mind.
    [[nodiscard]] std::optional<QString> PlaceToUse(const QString& chosen) const;

    /// Saves the shown document as another file, with everything that it uses from its own file.
    [[nodiscard]] bool SaveAsOther(const QString& file) const;
    /// Saves the other open documents of the shown file that have changes.
    [[nodiscard]] bool SaveOthers() const;
    /// Where a new drawing goes: beside the model that it shows. Empty when that has no file.
    [[nodiscard]] QString PlaceOfDrawing() const;

    /// Whether the user may write to the file now. Otherwise they know why not.
    [[nodiscard]] bool MayChange(const QString& file) const;
    /// Lets the links of the shown document follow a file or a document that has another address now.
    void TakeNewLinks(const QString& from, const QString& to) const;
    /// Whether the document keeps copies of its linked parts when it is saved to this file, see linked_files.cpp.
    [[nodiscard]] document::LinkedCopies CopiesFor(const QString& file) const;
    /// Says which linked parts of the opened document are not those of their files. Empty when all are.
    [[nodiscard]] QString OldParts() const;
    /// Takes over what other documents of the shown file changed. False when nothing is left to tell about.
    [[nodiscard]] bool UpdateOwn() const;
    /// Gives the shown document the revision that its file worked out when it was saved, see file_revisions.cpp.
    void TakeRevision() const;

    /// Lets a function of the core change a file, or a document inside a file. Also works for a file that only Qt can open.
    template <typename T>
    [[nodiscard]] static kernel::Result<T> Change(const QString& file, const std::function<kernel::Result<T>(const std::string& path)>& change) {
        kernel::Result<T> done;
        const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
            done = change(document::ComponentFileName(path));
            return done ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(done.error);
        });
        return written ? std::move(done) : kernel::Result<T>::Failure(written.error);
    }
    /// Takes a document out of its file.
    static kernel::Result<bool> Remove(const QString& document) { return Change<bool>(document, &document::RemoveFromFile); }

private:
    /// The addresses of the open documents of this file, also of the shown one
    [[nodiscard]] QStringList OpenIn(const QString& file, bool onlyModified) const;
    /// Asks which model of the file is meant. `canChooseOther` adds a button for another file, which gives an empty text.
    [[nodiscard]] std::optional<QString> ChooseIn(const QString& title, const std::vector<document::ContainedDocument>& models, bool canChooseOther) const;
    // The buttons of the window. They give the text that it shows then.
    [[nodiscard]] QString Rename(QWidget* parent, const document::ContainedDocument& chosen) const;
    [[nodiscard]] QString Delete(QWidget* parent, const document::ContainedDocument& chosen) const;
    [[nodiscard]] QString SaveOwn(QWidget* parent, const document::ContainedDocument& chosen) const;
    [[nodiscard]] QString Release(QWidget* parent, const document::ContainedDocument& chosen) const;
    [[nodiscard]] QString TakeIn(const QString& file) const;
    /// Saves what is open of the file, before the file itself changes. Gives why that was not possible, or nothing.
    [[nodiscard]] QString Prepare(QWidget* parent, const QString& file) const;
    [[nodiscard]] QString CopyHere(const QString& chosen) const;

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
