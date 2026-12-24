#pragma once

#include "file_path.hpp"
#include "spark3d/kernel/kernel_types.hpp"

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

/// A file that the user picked to open, at a path that the core can read.
class PickedFile {
public:
    explicit PickedFile(const QString& file) : PickedFile(file, CoreCanOpen(file)) {
    }
    PickedFile(const QString& file, bool direct);

    /// The path for the core. It has the same file name as the picked file, and is valid for as
    /// long as this object. When the file could not be read, nothing exists there.
    [[nodiscard]] const QString& ReadablePath() const noexcept { return path_; }

    /// Why the copy for the core could not be made, or empty.
    [[nodiscard]] const QString& Error() const noexcept { return error_; }

private:
    std::optional<QTemporaryDir> folder_;
    QString path_;
    QString error_;
};

/// Lets `write` create the file that the user picked to save. `write` gets the path to use, and
/// `file` stays as it was when `write` fails.
[[nodiscard]] kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write,
    bool direct);
[[nodiscard]] kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write);

} // namespace spark3d::ui::desktop
