// The server's certificate. It signs itself, so SPARK3D remembers its fingerprint instead of asking
// a certificate authority.
#include "spark3d/services/pdm/vault_server.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QSaveFile>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

#include <memory>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kCertificateFile = "server-certificate.pem";
constexpr const char* kKeyFile = "server-key.pem";

template <auto Free>
struct Deleter {
    template <typename T>
    void operator()(T* object) const {
        Free(object);
    }
};
using Key = std::unique_ptr<EVP_PKEY, Deleter<EVP_PKEY_free>>;
using Certificate = std::unique_ptr<X509, Deleter<X509_free>>;
using Memory = std::unique_ptr<BIO, Deleter<BIO_free_all>>;

void Must(bool ok) {
    if (!ok) {
        throw VaultError("The certificate of the server could not be made.");
    }
}

QByteArray TextOf(BIO* memory) {
    char* data = nullptr;
    const long size = BIO_get_mem_data(memory, &data);
    return {data, static_cast<qsizetype>(size)};
}

QString FileIn(const std::filesystem::path& folder, const char* name) {
    return QString::fromStdU16String((folder / name).u16string());
}

void Write(const QString& name, const QByteArray& text) {
    QSaveFile file(name);
    Must(file.open(QIODevice::WriteOnly) && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
         file.write(text) == text.size() && file.commit());
}

QByteArray Read(const QString& name) {
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void MakeIdentity(const std::filesystem::path& folder) {
    const Key key(EVP_EC_gen("P-256"));
    const Certificate certificate(X509_new());
    Must(key && certificate);
    unsigned char serial[16];
    Must(RAND_bytes(serial, sizeof(serial)) == 1);
    serial[0] = static_cast<unsigned char>((serial[0] & 0x7f) | 0x01);
    const std::unique_ptr<BIGNUM, Deleter<BN_free>> number(BN_bin2bn(serial, sizeof(serial), nullptr));
    Must(number && BN_to_ASN1_INTEGER(number.get(), X509_get_serialNumber(certificate.get())));
    X509* made = certificate.get();
    Must(X509_set_version(made, X509_VERSION_3) == 1);
    Must(X509_gmtime_adj(X509_getm_notBefore(made), -24L * 3600) && X509_time_adj_ex(X509_getm_notAfter(made), 365 * 30, 0, nullptr));
    Must(X509_set_pubkey(made, key.get()) == 1);
    // Names nothing about the computer or its owner.
    const std::unique_ptr<X509_NAME, Deleter<X509_NAME_free>> name(X509_NAME_new());
    const auto* title = reinterpret_cast<const unsigned char*>("SPARK3D PDM server");
    Must(name && X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, title, -1, -1, 0) == 1);
    Must(X509_set_subject_name(made, name.get()) == 1 && X509_set_issuer_name(made, name.get()) == 1);
    Must(X509_sign(made, key.get(), EVP_sha256()) > 0);

    const Memory keyText(BIO_new(BIO_s_mem()));
    const Memory certificateText(BIO_new(BIO_s_mem()));
    Must(PEM_write_bio_PrivateKey(keyText.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) == 1);
    Must(PEM_write_bio_X509(certificateText.get(), made) == 1);
    Write(FileIn(folder, kKeyFile), TextOf(keyText.get()));
    Write(FileIn(folder, kCertificateFile), TextOf(certificateText.get()));
}

} // namespace

ServerIdentity LoadOrMakeIdentity(const std::filesystem::path& folder) {
    // Never replaces files that are there, because every computer would then warn about the server.
    if (!QFile::exists(FileIn(folder, kCertificateFile)) || !QFile::exists(FileIn(folder, kKeyFile))) {
        MakeIdentity(folder);
    }
    ServerIdentity identity{QSslCertificate(Read(FileIn(folder, kCertificateFile))), QSslKey(Read(FileIn(folder, kKeyFile)), QSsl::Ec)};
    if (identity.certificate.isNull() || identity.key.isNull()) {
        throw VaultError("The certificate of the server cannot be read.");
    }
    return identity;
}

QString Fingerprint(const QSslCertificate& certificate) {
    if (certificate.isNull()) {
        return {};
    }
    const QString hex = QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex()).toUpper();
    QString text;
    for (qsizetype i = 0; i < hex.size(); i += 4) {
        if (i > 0) {
            text += QLatin1Char(' ');
        }
        text += hex.mid(i, 4);
    }
    return text;
}

QString FingerprintOf(const std::filesystem::path& folder) {
    return Fingerprint(QSslCertificate(Read(FileIn(folder, kCertificateFile))));
}

} // namespace spark3d::services::pdm
