#pragma once

#include "spark3d/services/pdm/vault.hpp"

#include <QByteArray>
#include <QObject>
#include <QSslCertificate>
#include <QSslKey>
#include <QString>

#include <memory>

class QTcpServer;
class QTcpSocket;

namespace spark3d::services::pdm {

class MailNotices;

/// The certificate that the server shows, with its private key. Made once and kept with the vault.
struct ServerIdentity {
    QSslCertificate certificate;
    QSslKey key;
};
[[nodiscard]] ServerIdentity LoadOrMakeIdentity(const std::filesystem::path& folder);
/// The certificate's SHA-256, in groups that people can compare.
[[nodiscard]] QString Fingerprint(const QSslCertificate& certificate);
/// The fingerprint of the vault in a folder of this computer. Empty before its server ran once.
[[nodiscard]] QString FingerprintOf(const std::filesystem::path& folder);

/// Lets SPARK3D on this and other computers use a vault, over HTTPS. Everything but the name of the
/// vault needs a user name and a password.
class VaultServer final : public QObject {
    Q_OBJECT

public:
    explicit VaultServer(const std::filesystem::path& folder, QObject* parent = nullptr);
    ~VaultServer() override;

    /// Starts to answer. Without `network`, only programs on this computer can connect. Port 0
    /// takes any free one. Throws VaultError.
    void Listen(int port, bool network);
    [[nodiscard]] int Port() const;
    [[nodiscard]] Vault& Files() noexcept { return vault_; }
    [[nodiscard]] QString CertificateFingerprint() const { return Fingerprint(identity_.certificate); }
    /// How long nobody has asked for anything.
    [[nodiscard]] qint64 IdleSeconds() const;

signals:
    /// An administrator asked the server to stop.
    void StopRequested();

private:
    class Connection;
    struct Sessions;
    void Accept();
    void DeleteOldViews();
    void SendNotices();
    /// Reads a part of the stored files, so that each is read once a month and damage is found early.
    void CheckSomeContents();

    Vault vault_;
    ServerIdentity identity_;
    std::unique_ptr<Sessions> sessions_;
    QTcpServer* server_ = nullptr;
    MailNotices* mail_ = nullptr;
    int connections_ = 0;
    qint64 lastNotices_ = 0;
    qint64 lastUse_ = 0;
};

} // namespace spark3d::services::pdm
