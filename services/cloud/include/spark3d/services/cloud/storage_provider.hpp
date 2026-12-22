#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::services::cloud {

struct StorageResult {
    bool ok = false;
    std::string error;
};

struct StorageConfig {
    std::string endpoint;     // e.g. "https://s3.amazonaws.com", "http://localhost:9000", or WebDAV URL
    std::string bucket;       // S3/MinIO bucket or WebDAV base path
    std::string region = "us-east-1";
    std::string accessKey;    // Loaded from ISecretStore (never hardcoded!)
    std::string secretKey;    // Loaded from ISecretStore (never hardcoded!)
    int timeoutMs = 30000;    // Gives up when a transfer makes no progress for this long
};

/// Abstract object/file storage provider supporting Local Disk, S3/MinIO, and WebDAV.
/// Keys that would leave the root folder or bucket are refused. Credentials are only sent over
/// https, or over http to this computer.
class IStorageProvider {
public:
    virtual ~IStorageProvider() = default;
    [[nodiscard]] virtual std::string Name() const = 0;
    virtual StorageResult Upload(const std::string& remoteKey, const std::vector<std::uint8_t>& data) = 0;
    virtual StorageResult Download(const std::string& remoteKey, std::vector<std::uint8_t>& outData) = 0;
    virtual StorageResult Remove(const std::string& remoteKey) = 0;
    [[nodiscard]] virtual bool Exists(const std::string& remoteKey) const = 0;
};

class LocalDiskStorageProvider final : public IStorageProvider {
public:
    explicit LocalDiskStorageProvider(std::filesystem::path rootDir);

    [[nodiscard]] std::string Name() const override { return "LocalDisk"; }
    StorageResult Upload(const std::string& remoteKey, const std::vector<std::uint8_t>& data) override;
    StorageResult Download(const std::string& remoteKey, std::vector<std::uint8_t>& outData) override;
    StorageResult Remove(const std::string& remoteKey) override;
    [[nodiscard]] bool Exists(const std::string& remoteKey) const override;

private:
    /// Returns an empty path when the key would leave the root folder.
    [[nodiscard]] std::filesystem::path Resolve(const std::string& remoteKey) const;
    std::filesystem::path rootDir_;
};

class S3StorageProvider final : public IStorageProvider {
public:
    explicit S3StorageProvider(StorageConfig config);

    [[nodiscard]] std::string Name() const override { return "S3/MinIO"; }
    StorageResult Upload(const std::string& remoteKey, const std::vector<std::uint8_t>& data) override;
    StorageResult Download(const std::string& remoteKey, std::vector<std::uint8_t>& outData) override;
    StorageResult Remove(const std::string& remoteKey) override;
    [[nodiscard]] bool Exists(const std::string& remoteKey) const override;

    struct SigV4Headers {
        std::string amzDate;
        std::string payloadSha256;
        std::string authorization;
    };

    /// Computes AWS Signature Version 4 headers (HMAC-SHA256) for S3/MinIO requests.
    [[nodiscard]] static SigV4Headers BuildSigV4Headers(
        const StorageConfig& config,
        const std::string& httpMethod,
        const std::string& hostHeader,
        const std::string& canonicalUri,
        const std::vector<std::uint8_t>& payload,
        const std::string& iso8601TimestampUtc);

private:
    StorageConfig config_;
};

class WebDavStorageProvider final : public IStorageProvider {
public:
    explicit WebDavStorageProvider(StorageConfig config);

    [[nodiscard]] std::string Name() const override { return "WebDAV"; }
    StorageResult Upload(const std::string& remoteKey, const std::vector<std::uint8_t>& data) override;
    StorageResult Download(const std::string& remoteKey, std::vector<std::uint8_t>& outData) override;
    StorageResult Remove(const std::string& remoteKey) override;
    [[nodiscard]] bool Exists(const std::string& remoteKey) const override;

private:
    StorageConfig config_;
};

/// Secure API key & token store backed by QtKeychain when linked,
/// falling back to OS-native Windows Credential Manager (wincred.h).
class ISecretStore {
public:
    virtual ~ISecretStore() = default;
    virtual StorageResult StoreSecret(const std::string& service, const std::string& key, const std::string& value) = 0;
    virtual StorageResult LoadSecret(const std::string& service, const std::string& key, std::string& outValue) = 0;
    virtual StorageResult DeleteSecret(const std::string& service, const std::string& key) = 0;
};

class KeychainSecretStore final : public ISecretStore {
public:
    StorageResult StoreSecret(const std::string& service, const std::string& key, const std::string& value) override;
    StorageResult LoadSecret(const std::string& service, const std::string& key, std::string& outValue) override;
    StorageResult DeleteSecret(const std::string& service, const std::string& key) override;
};

} // namespace spark3d::services::cloud
