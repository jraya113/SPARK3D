#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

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

/// What the person allows AI programs to do with files, beside the folder of the open document.
struct FileRules {
    QStringList folders; // With those inside
    bool mayReplace = false;

    [[nodiscard]] static FileRules Saved();
    void Save() const;
};

/// Decides where assistants may write. It remembers the files that they made, so that they can write those again.
class FileLimits {
public:
    /// Empty when an assistant may write `file`, also over one that is there. `input` are the arguments of its
    /// tool, and `folder` is that of the open document.
    [[nodiscard]] QString WhyNot(const QString& file, const QJsonObject& input, const QString& folder) const;
    /// True when an assistant made the file and nobody changed it since.
    [[nodiscard]] bool IsMade(const QString& file) const;
    /// An assistant has written the file.
    void Remember(const QString& file);

private:
    struct Stamp {
        qint64 size = 0;
        QDateTime changed;

        friend bool operator==(const Stamp&, const Stamp&) = default;
    };
    [[nodiscard]] static Stamp StampOf(const QString& file);

    QHash<QString, Stamp> made_;
};

} // namespace spark3d::ui::desktop
