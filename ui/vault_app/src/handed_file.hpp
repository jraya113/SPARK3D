#pragma once

#include <QString>

namespace spark3d::ui::vault_app {

/// A file for another app on Android, which gets one file and never the folder around it.
struct HandedFile {
    QString file;
    bool canChange = false; ///< What the other app saves goes into the file of the vault's folder.
    QString note;           ///< What the user should know, or empty
    QString problem;        ///< Why there is nothing to hand over
};

/// The file itself when it stands alone. One that needs other files is copied into `folder` together with them, as one
/// file. The other app can only look at such a copy, because changes to it would not come back.
[[nodiscard]] HandedFile HandOver(const QString& file, const QString& folder);

} // namespace spark3d::ui::vault_app
