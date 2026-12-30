#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>
#include <string>

namespace spark3d::ui::desktop {

/// The program of an add-on, and the messages to and from it. They are JSON-RPC 2.0, one message in a line, on the
/// input and output of the program, so nobody else can reach them. addon-kit/README.md describes them.
class AddonProcess final : public QObject {
    Q_OBJECT

public:
    using Answer = kernel::Result<std::string>; // JSON, or a reason in plain words

    explicit AddonProcess(QObject* parent = nullptr);
    /// Ends the program.
    ~AddonProcess() override;

    void Start(const QString& program, const QStringList& arguments, const QString& folder);
    /// `then` gets the answer later. It never comes when the program ends before.
    void Ask(const QString& method, const QJsonObject& arguments, std::function<void(const Answer&)> then);
    void Tell(const QString& method, const QJsonObject& arguments);
    /// The answer to Called
    void Reply(const QJsonValue& id, const Answer& answer);
    /// Closes the input, at which a program has to end, and stops it by force when it does not. Nothing is emitted any more.
    void End();
    /// Stops it by force. Ended comes soon.
    void Kill() { process_.kill(); }

    /// The longest message that a program may send
    static constexpr qsizetype kLongestMessage = 64 * 1024 * 1024;

signals:
    /// The program calls a function of SPARK3D, and waits for Reply when `id` is not undefined.
    void Called(const QJsonValue& id, const QString& function, const QJsonObject& arguments);
    /// The program is gone. `problem` says why, and is empty when it ended by itself without a fault.
    void Ended(const QString& problem);

private:
    void Read();
    void Take(const QByteArray& line);
    void Note(const QByteArray& text);
    void Finish(const QString& problem);
    [[nodiscard]] QString LastNote() const;

    QProcess process_;
    QByteArray unread_; // The start of a message
    QByteArray notes_;  // The end of what the program wrote besides messages, for its author
    std::map<int, std::function<void(const Answer&)>> asked_;
    int lastId_ = 0;
    bool isOver_ = false;
};

} // namespace spark3d::ui::desktop
