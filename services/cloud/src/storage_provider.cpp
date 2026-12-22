#include "spark3d/services/cloud/storage_provider.hpp"

#include "http_policy.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QEventLoop>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <fstream>

#ifdef SPARK3D_HAS_QTKEYCHAIN
#include <qt6keychain/keychain.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#pragma comment(lib, "advapi32.lib")
#endif

namespace spark3d::services::cloud {

namespace {

StorageResult DoHttpRequest(
    const QString& verb,
    const QUrl& url,
    const std::vector<std::uint8_t>* uploadData,
    std::vector<std::uint8_t>* downloadData,
    int timeoutMs,
    const std::string& bearerOrBasic = {},
    const S3StorageProvider::SigV4Headers* sigV4 = nullptr) {
    const bool hasCredentials = !bearerOrBasic.empty() || (sigV4 && !sigV4->authorization.empty());
    if (hasCredentials) {
        if (const auto error = CheckCredentialTransport(url); !error.empty()) {
            return {false, error};
        }
    }
    QNetworkAccessManager mgr;
    QNetworkRequest req(url);
    ApplyRequestPolicy(req, timeoutMs, hasCredentials);
    if (sigV4 && !sigV4->authorization.empty()) {
        req.setRawHeader("x-amz-date", QByteArray::fromStdString(sigV4->amzDate));
        req.setRawHeader("x-amz-content-sha256", QByteArray::fromStdString(sigV4->payloadSha256));
        req.setRawHeader("Authorization", QByteArray::fromStdString(sigV4->authorization));
    } else if (!bearerOrBasic.empty()) {
        req.setRawHeader("Authorization", QByteArray::fromStdString(bearerOrBasic));
    }
    QEventLoop loop;
    QNetworkReply* reply = nullptr;
    if (verb == QLatin1String("PUT") && uploadData) {
        reply = mgr.put(
            req,
            QByteArray(reinterpret_cast<const char*>(uploadData->data()),
                       static_cast<qsizetype>(uploadData->size())));
    } else if (verb == QLatin1String("GET")) {
        reply = mgr.get(req);
    } else if (verb == QLatin1String("DELETE")) {
        reply = mgr.deleteResource(req);
    } else if (verb == QLatin1String("HEAD")) {
        reply = mgr.head(req);
    } else {
        return {false, "Unsupported HTTP verb"};
    }
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();

    StorageResult res;
    if (reply->error() != QNetworkReply::NoError) {
        res.error = reply->errorString().toStdString();
    } else {
        res.ok = true;
        if (downloadData) {
            const QByteArray bytes = reply->readAll();
            downloadData->assign(
                reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                reinterpret_cast<const std::uint8_t*>(bytes.constData()) + bytes.size());
        }
    }
    reply->deleteLater();
    return res;
}

/// Percent-encodes a key for use in a URL and keeps its slashes. Returns an empty string for
/// keys that are empty or could climb out of the bucket or folder.
std::string EncodeKey(const std::string& remoteKey) {
    std::string encoded;
    std::size_t start = 0;
    while (true) {
        const auto end = remoteKey.find('/', start);
        const std::string segment = remoteKey.substr(start, end == std::string::npos ? end : end - start);
        if (segment.empty() || segment == "." || segment == "..") {
            return {};
        }
        encoded += EncodeSegment(segment);
        if (end == std::string::npos) {
            return encoded;
        }
        encoded += '/';
        start = end + 1;
    }
}

StorageResult InvalidKey(const std::string& remoteKey) {
    return {false, "Invalid storage key: '" + remoteKey + "'"};
}

} // namespace

// --- LocalDiskStorageProvider ---

LocalDiskStorageProvider::LocalDiskStorageProvider(std::filesystem::path rootDir)
    : rootDir_(std::move(rootDir)) {
    std::filesystem::create_directories(rootDir_);
}

std::filesystem::path LocalDiskStorageProvider::Resolve(const std::string& remoteKey) const {
    std::error_code ec;
    const auto root = std::filesystem::weakly_canonical(rootDir_, ec);
    if (ec) {
        return {};
    }
    // An absolute key replaces the root here, and links are followed, so both are caught below.
    const auto resolved = std::filesystem::weakly_canonical(root / remoteKey, ec);
    if (ec) {
        return {};
    }
    const auto relative = resolved.lexically_relative(root);
    if (relative.empty() || relative == "." || *relative.begin() == "..") {
        return {};
    }
    return resolved;
}

StorageResult LocalDiskStorageProvider::Upload(
    const std::string& remoteKey,
    const std::vector<std::uint8_t>& data) {
    const auto p = Resolve(remoteKey);
    if (p.empty()) {
        return InvalidKey(remoteKey);
    }
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    if (ec) {
        return {false, "LocalDisk upload failed: " + ec.message()};
    }
    std::ofstream ofs(p, std::ios::binary);
    if (!ofs) {
        return {false, "LocalDisk upload failed: cannot open " + p.string()};
    }
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    ofs.close();
    return {static_cast<bool>(ofs), ofs ? "" : "Write error"};
}

StorageResult LocalDiskStorageProvider::Download(
    const std::string& remoteKey,
    std::vector<std::uint8_t>& outData) {
    const auto p = Resolve(remoteKey);
    if (p.empty()) {
        return InvalidKey(remoteKey);
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) {
        return {false, "LocalDisk download failed: file not found " + p.string()};
    }
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return {false, "LocalDisk download failed: cannot open " + p.string()};
    }
    const auto sz = static_cast<std::size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> data(sz);
    if (!ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz))) {
        return {false, "LocalDisk download failed: read error in " + p.string()};
    }
    outData = std::move(data);
    return {true, ""};
}

StorageResult LocalDiskStorageProvider::Remove(const std::string& remoteKey) {
    const auto p = Resolve(remoteKey);
    if (p.empty()) {
        return InvalidKey(remoteKey);
    }
    std::error_code ec;
    const bool removed = std::filesystem::remove(p, ec);
    return {removed && !ec, ec ? ec.message() : (removed ? "" : "File not found")};
}

bool LocalDiskStorageProvider::Exists(const std::string& remoteKey) const {
    const auto p = Resolve(remoteKey);
    std::error_code ec;
    return !p.empty() && std::filesystem::exists(p, ec);
}

// --- S3StorageProvider ---

S3StorageProvider::S3StorageProvider(StorageConfig config)
    : config_(std::move(config)) {}

S3StorageProvider::SigV4Headers S3StorageProvider::BuildSigV4Headers(
    const StorageConfig& config,
    const std::string& httpMethod,
    const std::string& hostHeader,
    const std::string& canonicalUri,
    const std::vector<std::uint8_t>& payload,
    const std::string& iso8601TimestampUtc) {
    SigV4Headers out;
    out.amzDate = iso8601TimestampUtc;
    const std::string dateStamp = iso8601TimestampUtc.substr(0, 8);
    const std::string region = config.region.empty() ? "us-east-1" : config.region;

    const QByteArray payloadBytes(
        reinterpret_cast<const char*>(payload.data()),
        static_cast<qsizetype>(payload.size()));
    const QByteArray payloadHashHex =
        QCryptographicHash::hash(payloadBytes, QCryptographicHash::Sha256).toHex();
    out.payloadSha256 = payloadHashHex.toStdString();

    if (config.accessKey.empty() || config.secretKey.empty()) {
        return out;
    }

    const std::string signedHeaders = "host;x-amz-content-sha256;x-amz-date";
    const std::string canonicalHeaders =
        "host:" + hostHeader + "\n" +
        "x-amz-content-sha256:" + out.payloadSha256 + "\n" +
        "x-amz-date:" + out.amzDate + "\n";

    const std::string canonicalRequest =
        httpMethod + "\n" +
        canonicalUri + "\n" +
        "\n" + // empty canonical query string
        canonicalHeaders + "\n" +
        signedHeaders + "\n" +
        out.payloadSha256;

    const QByteArray canonicalReqHashHex = QCryptographicHash::hash(
        QByteArray::fromStdString(canonicalRequest), QCryptographicHash::Sha256).toHex();

    const std::string credentialScope = dateStamp + "/" + region + "/s3/aws4_request";
    const std::string stringToSign =
        "AWS4-HMAC-SHA256\n" +
        out.amzDate + "\n" +
        credentialScope + "\n" +
        canonicalReqHashHex.toStdString();

    auto hmac = [](const QByteArray& key, const std::string& msg) -> QByteArray {
        return QMessageAuthenticationCode::hash(
            QByteArray::fromStdString(msg), key, QCryptographicHash::Sha256);
    };

    const QByteArray kDate = hmac(QByteArray::fromStdString("AWS4" + config.secretKey), dateStamp);
    const QByteArray kRegion = hmac(kDate, region);
    const QByteArray kService = hmac(kRegion, "s3");
    const QByteArray kSigning = hmac(kService, "aws4_request");
    const QByteArray signatureHex = hmac(kSigning, stringToSign).toHex();

    out.authorization =
        "AWS4-HMAC-SHA256 Credential=" + config.accessKey + "/" + credentialScope +
        ", SignedHeaders=" + signedHeaders +
        ", Signature=" + signatureHex.toStdString();
    return out;
}

namespace {

StorageResult DoS3Request(
    const StorageConfig& config,
    const QString& verb,
    const std::string& remoteKey,
    const std::vector<std::uint8_t>* uploadData,
    std::vector<std::uint8_t>* downloadData) {
    const std::string encodedKey = EncodeKey(remoteKey);
    if (encodedKey.empty()) {
        return InvalidKey(remoteKey);
    }
    const std::string canonicalUri = "/" + EncodeSegment(config.bucket) + "/" + encodedKey;
    const QUrl url(QString::fromStdString(config.endpoint + canonicalUri));
    std::string host = url.host().toStdString();
    if (url.port() > 0) {
        host += ":" + std::to_string(url.port());
    }
    const std::string ts = QDateTime::currentDateTimeUtc()
                               .toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"))
                               .toStdString();
    static const std::vector<std::uint8_t> kEmptyPayload;
    const auto sig = S3StorageProvider::BuildSigV4Headers(
        config, verb.toStdString(), host, canonicalUri,
        uploadData ? *uploadData : kEmptyPayload, ts);
    return DoHttpRequest(verb, url, uploadData, downloadData, config.timeoutMs, {}, &sig);
}

} // namespace

StorageResult S3StorageProvider::Upload(
    const std::string& remoteKey,
    const std::vector<std::uint8_t>& data) {
    return DoS3Request(config_, QStringLiteral("PUT"), remoteKey, &data, nullptr);
}

StorageResult S3StorageProvider::Download(
    const std::string& remoteKey,
    std::vector<std::uint8_t>& outData) {
    return DoS3Request(config_, QStringLiteral("GET"), remoteKey, nullptr, &outData);
}

StorageResult S3StorageProvider::Remove(const std::string& remoteKey) {
    return DoS3Request(config_, QStringLiteral("DELETE"), remoteKey, nullptr, nullptr);
}

bool S3StorageProvider::Exists(const std::string& remoteKey) const {
    return DoS3Request(config_, QStringLiteral("HEAD"), remoteKey, nullptr, nullptr).ok;
}

// --- WebDavStorageProvider ---

namespace {

StorageResult DoWebDavRequest(
    const StorageConfig& config,
    const QString& verb,
    const std::string& remoteKey,
    const std::vector<std::uint8_t>* uploadData,
    std::vector<std::uint8_t>* downloadData) {
    const std::string encodedKey = EncodeKey(remoteKey);
    if (encodedKey.empty()) {
        return InvalidKey(remoteKey);
    }
    const QUrl url(QString::fromStdString(config.endpoint + "/" + config.bucket + "/" + encodedKey));
    std::string auth;
    if (!config.secretKey.empty()) {
        auth = "Basic " +
               QByteArray::fromStdString(config.accessKey + ":" + config.secretKey).toBase64().toStdString();
    }
    return DoHttpRequest(verb, url, uploadData, downloadData, config.timeoutMs, auth);
}

} // namespace

WebDavStorageProvider::WebDavStorageProvider(StorageConfig config)
    : config_(std::move(config)) {}

StorageResult WebDavStorageProvider::Upload(
    const std::string& remoteKey,
    const std::vector<std::uint8_t>& data) {
    return DoWebDavRequest(config_, QStringLiteral("PUT"), remoteKey, &data, nullptr);
}

StorageResult WebDavStorageProvider::Download(
    const std::string& remoteKey,
    std::vector<std::uint8_t>& outData) {
    return DoWebDavRequest(config_, QStringLiteral("GET"), remoteKey, nullptr, &outData);
}

StorageResult WebDavStorageProvider::Remove(const std::string& remoteKey) {
    return DoWebDavRequest(config_, QStringLiteral("DELETE"), remoteKey, nullptr, nullptr);
}

bool WebDavStorageProvider::Exists(const std::string& remoteKey) const {
    return DoWebDavRequest(config_, QStringLiteral("HEAD"), remoteKey, nullptr, nullptr).ok;
}

// --- KeychainSecretStore ---

StorageResult KeychainSecretStore::StoreSecret(
    const std::string& service,
    const std::string& key,
    const std::string& value) {
#ifdef SPARK3D_HAS_QTKEYCHAIN
    QKeychain::WritePasswordJob job(QString::fromStdString(service));
    job.setKey(QString::fromStdString(key));
    job.setTextData(QString::fromStdString(value));
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    return {job.error() == QKeychain::NoError, job.errorString().toStdString()};
#elif defined(_WIN32)
    const std::string target = service + "/" + key;
    const std::wstring wTarget(target.begin(), target.end());
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(wTarget.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(value.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const BOOL ok = CredWriteW(&cred, 0);
    return {ok == TRUE, ok ? "" : "CredWriteW failed"};
#else
    (void)service; (void)key; (void)value;
    return {false, "QtKeychain not linked on this platform"};
#endif
}

StorageResult KeychainSecretStore::LoadSecret(
    const std::string& service,
    const std::string& key,
    std::string& outValue) {
#ifdef SPARK3D_HAS_QTKEYCHAIN
    QKeychain::ReadPasswordJob job(QString::fromStdString(service));
    job.setKey(QString::fromStdString(key));
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    if (job.error() != QKeychain::NoError) {
        return {false, job.errorString().toStdString()};
    }
    outValue = job.textData().toStdString();
    return {true, ""};
#elif defined(_WIN32)
    const std::string target = service + "/" + key;
    const std::wstring wTarget(target.begin(), target.end());
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(wTarget.c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
        return {false, "Credential not found"};
    }
    outValue.assign(
        reinterpret_cast<const char*>(cred->CredentialBlob),
        cred->CredentialBlobSize);
    CredFree(cred);
    return {true, ""};
#else
    (void)service; (void)key; (void)outValue;
    return {false, "QtKeychain not linked on this platform"};
#endif
}

StorageResult KeychainSecretStore::DeleteSecret(
    const std::string& service,
    const std::string& key) {
#ifdef SPARK3D_HAS_QTKEYCHAIN
    QKeychain::DeletePasswordJob job(QString::fromStdString(service));
    job.setKey(QString::fromStdString(key));
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    return {job.error() == QKeychain::NoError, job.errorString().toStdString()};
#elif defined(_WIN32)
    const std::string target = service + "/" + key;
    const std::wstring wTarget(target.begin(), target.end());
    const BOOL ok = CredDeleteW(wTarget.c_str(), CRED_TYPE_GENERIC, 0);
    return {ok == TRUE, ok ? "" : "CredDeleteW failed"};
#else
    (void)service; (void)key;
    return {false, "QtKeychain not linked on this platform"};
#endif
}

} // namespace spark3d::services::cloud
