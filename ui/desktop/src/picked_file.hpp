#pragma once

#include "file_path.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <QByteArray>
#include <QString>
#include <QTemporaryDir>
#include <QtGlobal>

#include <filesystem>
#include <functional>
#include <optional>

namespace spark3d::ui::desktop {

/// Whether the core may open the files that the system's file picker returns. Tablets give that
/// right to Qt's file classes only, so there the core works on a temporary copy.
#if defined(Q_OS_IOS) || defined(Q_OS_ANDROID)
inline constexpr bool kCoreCanOpenPickedFiles = false;
#else
inline constexpr bool kCoreCanOpenPickedFiles = true;
#endif

/// Whether the core may open this file. On tablets it may as long as the file lies in the app's own
/// folder, like the copies of a vault do.
[[nodiscard]] bool CoreCanOpen(const QString& file);

/// Lets a test have files that only Qt can open, as all outside the app's own folder are on a tablet.
void HandleFilesAsOnATablet(bool on);

/// The core works on a copy of a file that it cannot open. An open document inside such a file has its address in the copy.
/// Gives the picked file that this copy, or the document in it, belongs to. Empty for all others.
[[nodiscard]] QString PickedOf(const QString& document);

/// Where the core finds a document that is open. Differs from its address for a file that the core cannot open.
[[nodiscard]] QString CorePath(const QString& document);

/// A document by the file that the user picked, for what is read again after the program was closed.
struct LastingPlace {
    QString file;
    QString inside; // Only for a document inside a file that the core cannot open
};
[[nodiscard]] LastingPlace LastingPlaceOf(const QString& document);
/// The address of the document now. Empty when it is in a file that cannot be read any more.
[[nodiscard]] QString PlaceNow(const LastingPlace& place);

/// Whether this is an address that a tablet's file picker returned, not a path. An address must stay as it is: it
/// often ends in a number, and with an ending added it leads nowhere.
[[nodiscard]] bool IsFileAddress(const QString& file);

/// How a message names this file: a path stays whole, and an address becomes the name of its file.
[[nodiscard]] QString ShownFile(const QString& file);

/// The name of a picked file with its ending at the end, also where Android numbered it as "Part1.stl (1)".
[[nodiscard]] QString NameWithEnding(const QString& file);

/// A file that the user picked to open, at a path that the core can read.
class PickedFile {
public:
    explicit PickedFile(const QString& file) : PickedFile(file, CoreCanOpen(file)) {
    }
    PickedFile(const QString& file, bool direct);

    /// The path for the core. It has the same file name as the picked file, and is valid for as
    /// long as this object, or as long as the program runs for a file of SPARK3D. When the file could not be read,
    /// nothing exists there.
    [[nodiscard]] const QString& ReadablePath() const noexcept { return path_; }

    /// Why the copy for the core could not be made, or empty.
    [[nodiscard]] const QString& Error() const noexcept { return error_; }

private:
    std::optional<QTemporaryDir> folder_;
    QString path_;
    QString error_;
};

/// The path at which a document can go on using a picked file, such as a part that it places. On tablets the core cannot
/// open the picked one, so this is a copy in the app's own folder. Picking the same file again brings the copy up to date.
[[nodiscard]] kernel::Result<QString> FileToLink(const QString& file, bool direct);
[[nodiscard]] inline kernel::Result<QString> FileToLink(const QString& file) {
    return FileToLink(file, CoreCanOpen(file));
}

/// Lets `write` create the file that the user picked to save. `write` gets the path to use, and
/// `file` stays as it was when `write` fails. For a document inside a picked file, or the core's path of that file, `write`
/// changes the copy, and the picked file then gets all of it.
[[nodiscard]] kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write,
    bool direct);
[[nodiscard]] kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write);

/// Writes `text` to the file that the user picked to save. An old version stays whole when that fails, except on
/// tablets: they let the app write to the picked file only, not to a new one beside it.
[[nodiscard]] kernel::Result<bool> WritePickedText(const QString& file, const QByteArray& text, bool canWriteBeside = kCoreCanOpenPickedFiles);

} // namespace spark3d::ui::desktop
