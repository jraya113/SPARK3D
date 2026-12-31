#pragma once
// A mail server for the tests that keeps what it gets. It never passes anything on.

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include <QByteArray>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#include <QTcpServer>

#include <memory>
#include <utility>
#include <vector>

/// A certificate for "localhost" that is made anew in each run, so that no key is in the source.
struct MailIdentity {
    QSslCertificate certificate;
    QSslKey key;

    static MailIdentity Make() {
        const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), EVP_PKEY_free);
        const std::unique_ptr<X509, decltype(&X509_free)> made(X509_new(), X509_free);
        X509_set_version(made.get(), X509_VERSION_3);
        ASN1_INTEGER_set(X509_get_serialNumber(made.get()), 1);
        X509_gmtime_adj(X509_getm_notBefore(made.get()), -3600);
        X509_gmtime_adj(X509_getm_notAfter(made.get()), 3600);
        X509_set_pubkey(made.get(), key.get());
        const std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> name(X509_NAME_new(), X509_NAME_free);
        X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("localhost"), -1, -1, 0);
        X509_set_subject_name(made.get(), name.get());
        X509_set_issuer_name(made.get(), name.get());
        const std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)> names(X509V3_EXT_conf_nid(nullptr, nullptr, NID_subject_alt_name, "DNS:localhost"),
                                                                                   X509_EXTENSION_free);
        X509_add_ext(made.get(), names.get(), -1);
        X509_sign(made.get(), key.get(), EVP_sha256());
        const auto text = [](auto write) {
            const std::unique_ptr<BIO, decltype(&BIO_free_all)> memory(BIO_new(BIO_s_mem()), BIO_free_all);
            write(memory.get());
            char* data = nullptr;
            const long size = BIO_get_mem_data(memory.get(), &data);
            return QByteArray(data, static_cast<qsizetype>(size));
        };
        return {QSslCertificate(text([&](BIO* out) { PEM_write_bio_X509(out, made.get()); })),
                QSslKey(text([&](BIO* out) { PEM_write_bio_PrivateKey(out, key.get(), nullptr, nullptr, 0, nullptr, nullptr); }), QSsl::Ec)};
    }
};

class MailStandIn final : public QTcpServer {
public:
    explicit MailStandIn(bool direct = false) : direct_(direct), before_(QSslConfiguration::defaultConfiguration()) {
        auto trusting = before_;
        trusting.addCaCertificate(identity_.certificate);
        QSslConfiguration::setDefaultConfiguration(trusting);
        listen(QHostAddress::LocalHost);
    }
    ~MailStandIn() override { QSslConfiguration::setDefaultConfiguration(before_); }
    MailStandIn(const MailStandIn&) = delete;
    MailStandIn& operator=(const MailStandIn&) = delete;

    struct Letter {
        QByteArray to;
        QByteArray head;
        QString text;
    };
    std::vector<Letter> letters;
    QByteArray beforeEncryption; // What came in the clear
    QByteArray signIn;           // User and password as they came
    QByteArray ways = "PLAIN LOGIN";
    QByteArray refusedAddress;
    bool hasEncryption = true;
    bool saysTooMuch = false; // More after its answer to STARTTLS
    bool refusesPassword = false;

protected:
    void incomingConnection(qintptr handle) override {
        auto* socket = new QSslSocket(this);
        socket->setSocketDescriptor(handle);
        socket->setLocalCertificate(identity_.certificate);
        socket->setPrivateKey(identity_.key);
        auto talk = std::make_shared<Talk>();
        connect(socket, &QSslSocket::readyRead, this, [this, socket, talk]() {
            while (socket->canReadLine()) {
                const auto line = socket->readLine().trimmed();
                if (!socket->isEncrypted()) {
                    beforeEncryption += line + '\n';
                }
                socket->write(Answer(*socket, *talk, line));
            }
        });
        connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
        if (direct_) {
            connect(socket, &QSslSocket::encrypted, socket, [socket]() { socket->write("220 ready\r\n"); });
            socket->startServerEncryption();
        } else {
            socket->write("220-hello\r\n220 ready\r\n");
        }
    }

private:
    struct Talk {
        Letter letter;
        QByteArray data;
        int loginSteps = 0;
        bool isData = false;
    };
    QByteArray Answer(QSslSocket& socket, Talk& talk, const QByteArray& line) {
        if (talk.isData) {
            return TakeData(talk, line);
        }
        if (talk.loginSteps > 0) {
            signIn += QByteArray::fromBase64(line) + ' ';
            return --talk.loginSteps > 0 ? QByteArray("334 UGFzc3dvcmQ6\r\n") : SignedIn();
        }
        if (line.startsWith("EHLO")) {
            const QByteArray last = socket.isEncrypted() ? QByteArray("AUTH " + ways) : QByteArray(hasEncryption ? "STARTTLS" : "HELP");
            return "250-localhost\r\n250 " + last + "\r\n";
        }
        if (line == "STARTTLS") {
            socket.write(saysTooMuch ? "220 go\r\n250 added by someone\r\n" : "220 go\r\n");
            socket.flush();
            socket.startServerEncryption();
            return {};
        }
        if (line.startsWith("AUTH PLAIN ")) {
            signIn = QByteArray::fromBase64(line.mid(11)).replace('\0', ' ');
            return SignedIn();
        }
        if (line == "AUTH LOGIN") {
            talk.loginSteps = 2;
            return "334 VXNlcm5hbWU6\r\n";
        }
        if (line.startsWith("RCPT TO:")) {
            talk.letter.to = line.mid(9).chopped(1);
            return talk.letter.to == refusedAddress ? "550 nobody here\r\n" : "250 ok\r\n";
        }
        if (line == "DATA") {
            talk.isData = true;
            return "354 go on\r\n";
        }
        return "250 ok\r\n";
    }
    QByteArray SignedIn() const { return refusesPassword ? "535 wrong\r\n" : "235 ok\r\n"; }
    QByteArray TakeData(Talk& talk, const QByteArray& line) {
        if (line != ".") {
            talk.data += line + '\n';
            return {};
        }
        const auto end = talk.data.indexOf("\n\n");
        talk.letter.head = talk.data.left(end + 1);
        talk.letter.text = QString::fromUtf8(QByteArray::fromBase64(talk.data.mid(end)));
        letters.push_back(talk.letter);
        talk.isData = false;
        return "250 taken\r\n";
    }

    MailIdentity identity_ = MailIdentity::Make();
    bool direct_ = false;
    QSslConfiguration before_;
};
