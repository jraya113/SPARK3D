#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <utility>

class QLocalServer;
class QLocalSocket;

namespace spark3d::ui::desktop {

/// Where the programs of this user meet `program`. Spark Build has a place of its own, so that it can run beside SPARK3D.
/// A test uses a name of its own.
[[nodiscard]] QString OpenPlace(const QString& program);

/// Takes files that another program wants to show in this one, so that it needs no second window. Only programs of the
/// same user reach it.
class OpenListener final : public QObject {
public:
    /// Returns whether it takes the file. It is called while the other program waits, so it opens the file later.
    using Take = std::function<bool(const QString& file)>;

    /// `program` is the file of this program. Requests for another one are refused, such as for an older version.
    OpenListener(const QString& program, Take take, QObject* parent, QString place);
    OpenListener(const QString& program, Take take, QObject* parent)
        : OpenListener(program, std::move(take), parent, OpenPlace(program)) {}

    /// Begins to listen, unless another window of the program already does. Can be called again when that one is closed.
    void Listen();
    [[nodiscard]] bool IsListening() const;

private:
    void Read(QLocalSocket& socket);

    QString place_;
    QString program_;
    Take take_;
    QLocalServer* server_ = nullptr;
};

/// Shows a file in the open window of `program`. False when there is none, or when it is busy.
[[nodiscard]] bool OpenInRunning(const QString& program, const QString& file, const QString& place);

} // namespace spark3d::ui::desktop
