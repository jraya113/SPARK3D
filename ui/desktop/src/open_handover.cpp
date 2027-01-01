#include "spark3d/ui/desktop/open_handover.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QLocalServer>
#include <QLocalSocket>

#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace spark3d::ui::desktop {

namespace {

constexpr int kConnectTime = 500; // Milliseconds
constexpr int kAnswerTime = 1500; // A program that hangs does not hold up the other one.
constexpr qsizetype kLongest = 1 << 16;
constexpr char kEnd = '\0'; // In no file name
constexpr const char* kTaken = "taken";

QString OnDisk(const QString& program) {
    const QFileInfo info(program);
    const QString place = info.canonicalFilePath();
#ifdef Q_OS_WIN
    return place.toLower();
#else
    return place;
#endif
}

} // namespace

QString OpenPlace(const QString& program) {
    // One for each user, because Windows has the same names for everyone on the computer
    const auto user = QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    // SPARK3D keeps the place that older versions of Spark Vault know.
    const QString name = QFileInfo(program).fileName().remove(QLatin1Char('-')).remove(QLatin1Char(' ')).toLower();
    return (name.startsWith(QLatin1String("sparkbuild")) ? QStringLiteral("sparkbuild-open-") : QStringLiteral("spark3d-open-")) +
           QString::fromLatin1(user);
}

OpenListener::OpenListener(const QString& program, Take take, QObject* parent, QString place)
    : QObject(parent), place_(std::move(place)), program_(OnDisk(program)), take_(std::move(take)), server_(new QLocalServer(this)) {
    server_->setSocketOptions(QLocalServer::UserAccessOption);
    connect(server_, &QLocalServer::newConnection, this, [this]() {
        while (auto* socket = server_->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { Read(*socket); });
            Read(*socket);
        }
    });
}

bool OpenListener::IsListening() const { return server_->isListening(); }

void OpenListener::Listen() {
    if (server_->isListening()) {
        return;
    }
    QLocalSocket other;
    other.connectToServer(place_);
    if (other.waitForConnected(kConnectTime)) {
        return;
    }
    QLocalServer::removeServer(place_); // What a crash left
    server_->listen(place_);
}

void OpenListener::Read(QLocalSocket& socket) {
    if (socket.bytesAvailable() > kLongest) {
        socket.abort();
        return;
    }
    if (const QByteArray sent = socket.peek(kLongest); sent.count(kEnd) < 2) {
        return; // The rest is on its way.
    }
    const QList<QByteArray> parts = socket.readAll().split(kEnd);
    const QString file = QString::fromUtf8(parts[1]);
    const bool isForUs = !program_.isEmpty() && OnDisk(QString::fromUtf8(parts[0])) == program_;
    const bool taken = isForUs && QFileInfo(file).isAbsolute() && QFileInfo(file).isFile() && take_(file);
    socket.write(taken ? kTaken : "refused");
    socket.flush();
    socket.disconnectFromServer();
}

bool OpenInRunning(const QString& program, const QString& file, const QString& place) {
    QLocalSocket socket;
    socket.connectToServer(place);
    if (!socket.waitForConnected(kConnectTime)) {
        return false;
    }
#ifdef Q_OS_WIN
    AllowSetForegroundWindow(ASFW_ANY); // Windows lets only the program in front bring another one there.
#endif
    socket.write(program.toUtf8() + kEnd + QFileInfo(file).absoluteFilePath().toUtf8() + kEnd);
    socket.flush();
    const QByteArray taken(kTaken);
    while (socket.bytesAvailable() < taken.size() && socket.waitForReadyRead(kAnswerTime)) {
    }
    return socket.readAll() == taken;
}

} // namespace spark3d::ui::desktop
