#include "addon_process.hpp"

#include <QJsonDocument>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kTimeToEnd = 2000;      // Milliseconds
constexpr qsizetype kLongestNotes = 4096;
constexpr int kFailed = -32000; // The code of JSON-RPC for "it did not work". The reason is in the message.

QByteArray AsLine(const QJsonObject& message) {
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace

AddonProcess::AddonProcess(QObject* parent)
    : QObject(parent) {
    connect(&process_, &QProcess::readyReadStandardOutput, this, &AddonProcess::Read);
    connect(&process_, &QProcess::readyReadStandardError, this, [this]() { Note(process_.readAllStandardError()); });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            Finish(tr("It could not be started. %1").arg(process_.errorString()));
        }
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        Read(); // What it said last
        Note(process_.readAllStandardError());
        const bool isGood = status == QProcess::NormalExit && code == 0;
        Finish(isGood ? QString() : tr("It has stopped because of a fault. %1").arg(LastNote()).trimmed());
    });
}

AddonProcess::~AddonProcess() {
    End();
}

void AddonProcess::Start(const QString& program, const QStringList& arguments, const QString& folder) {
    process_.setWorkingDirectory(folder);
    process_.start(program, arguments);
}

void AddonProcess::Ask(const QString& method, const QJsonObject& arguments, std::function<void(const Answer&)> then) {
    asked_[++lastId_] = std::move(then);
    process_.write(AsLine({{"jsonrpc", "2.0"}, {"id", lastId_}, {"method", method}, {"params", arguments}}));
}

void AddonProcess::Tell(const QString& method, const QJsonObject& arguments) {
    process_.write(AsLine({{"jsonrpc", "2.0"}, {"method", method}, {"params", arguments}}));
}

void AddonProcess::Reply(const QJsonValue& id, const Answer& answer) {
    if (isOver_ || id.isUndefined()) {
        return;
    }
    if (!answer) {
        const QJsonObject error{{"code", kFailed}, {"message", QString::fromStdString(answer.error)}};
        process_.write(AsLine({{"jsonrpc", "2.0"}, {"id", id}, {"error", error}}));
        return;
    }
    // The answer is JSON already, and reading it again only to write it would take long for a large one.
    QByteArray line = AsLine({{"jsonrpc", "2.0"}, {"id", id}});
    line.chop(2); // The brace and the end of the line
    line += ",\"result\":" + QByteArray::fromStdString(answer.value).replace('\n', ' ') + "}\n"; // In JSON, only between values
    process_.write(line);
}

void AddonProcess::End() {
    isOver_ = true;
    asked_.clear();
    if (process_.state() == QProcess::NotRunning) {
        return;
    }
    process_.closeWriteChannel();
    if (!process_.waitForFinished(kTimeToEnd)) {
        process_.kill();
        process_.waitForFinished(kTimeToEnd);
    }
}

void AddonProcess::Read() {
    unread_ += process_.readAllStandardOutput();
    qsizetype start = 0;
    for (qsizetype end = unread_.indexOf('\n'); end >= 0 && !isOver_; end = unread_.indexOf('\n', start)) {
        const QByteArray line = unread_.mid(start, end - start).trimmed();
        start = end + 1;
        if (!line.isEmpty()) {
            Take(line);
        }
    }
    unread_.remove(0, start);
    if (unread_.size() > kLongestMessage && !isOver_) {
        Finish(tr("It sent a message that is too long."));
        process_.kill();
    }
}

void AddonProcess::Take(const QByteArray& line) {
    const auto message = QJsonDocument::fromJson(line).object();
    if (const auto method = message["method"]; method.isString()) {
        emit Called(message.contains("id") ? message["id"] : QJsonValue(QJsonValue::Undefined), method.toString(), message["params"].toObject());
        return;
    }
    const auto found = asked_.find(message["id"].toInt());
    if (found == asked_.end()) {
        Note(line + '\n'); // Such as a line that the author prints to look for a fault
        return;
    }
    const auto then = std::move(found->second);
    asked_.erase(found);
    if (const auto error = message["error"]; error.isObject()) {
        const auto reason = error["message"].toString();
        then(Answer::Failure(reason.isEmpty() ? tr("The add-on does not say what went wrong.").toStdString() : reason.toStdString()));
    } else {
        then(Answer::Success({})); // SPARK3D asks nothing whose answer matters.
    }
}

void AddonProcess::Note(const QByteArray& text) {
    notes_ = (notes_ + text).right(kLongestNotes);
}

QString AddonProcess::LastNote() const {
    const QByteArray all = notes_.trimmed();
    return QString::fromUtf8(all.mid(all.lastIndexOf('\n') + 1)).trimmed();
}

void AddonProcess::Finish(const QString& problem) {
    if (!std::exchange(isOver_, true)) {
        asked_.clear();
        emit Ended(problem);
    }
}

} // namespace spark3d::ui::desktop
