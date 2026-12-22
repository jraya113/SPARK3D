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

/// A file that the user picked to open, at a path that the core can read.
class PickedFile {
public:
    explicit PickedFile(const QString& file, bool direct = kCoreCanOpenPickedFiles);

    /// The path for the core. It has the same file name as the picked file, and is valid for as
    /// long as this object. When the file could not be read, nothing exists there.
    [[nodiscard]] const QString& ReadablePath() const noexcept { return path_; }

private:
    std::optional<QTemporaryDir> folder_;
    QString path_;
};

/// Lets `write` create the file that the user picked to save. `write` gets the path to use, and
/// `file` stays as it was when `write` fails.
[[nodiscard]] kernel::Result<bool> WritePickedFile(
    const QString& file,
    const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write,
    bool direct = kCoreCanOpenPickedFiles);

} // namespace spark3d::ui::desktop
