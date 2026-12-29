#pragma once

#include <QJsonObject>
#include <QString>

#include <string>

namespace spark3d::ui::desktop {

/// A file that an assistant wants to write, or the reason why it may not.
struct WantedPath {
    QString file;
    QString error;
};

/// The server that a path leads to, also when it does so only after "/./" and the like are taken out.
[[nodiscard]] std::string ServerBehind(const QString& path);

/// `document` is the file of the open document, and `folder` where a name without one goes.
[[nodiscard]] WantedPath WantedFile(const QString& asked, const QString& document, const QString& folder);

/// Empty when an assistant may write the file as far as a vault is concerned.
[[nodiscard]] QString WhyNotInVault(const QString& file);

/// Empty when an assistant may write the file, also over one that is there. `input` are the arguments of its tool.
[[nodiscard]] QString WhyNotReplace(const QString& file, const QJsonObject& input);

} // namespace spark3d::ui::desktop
