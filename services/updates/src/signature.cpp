#include "spark3d/services/updates/signature.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace spark3d::services::updates {

namespace {

constexpr std::size_t kIdSize = 8;
constexpr std::size_t kKeySize = 32;
constexpr std::size_t kSignatureSize = 64;
constexpr std::size_t kSumLetters = 64;
constexpr std::string_view kKeyKind = "Ed";
constexpr std::string_view kHashedKind = "ED";
constexpr std::string_view kComment = "trusted comment: ";

struct Free {
    void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
    void operator()(EVP_MD_CTX* context) const { EVP_MD_CTX_free(context); }
};

const unsigned char* Bytes(std::string_view text) {
    return reinterpret_cast<const unsigned char*>(text.data()); // OpenSSL reads bytes, and any object may be read as such.
}

std::vector<std::string_view> Lines(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        out.push_back(line);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return out;
}

/// Exactly `size` bytes, or nothing
std::optional<std::string> FromBase64(std::string_view text, std::size_t size) {
    if (text.size() != (size + 2) / 3 * 4) {
        return std::nullopt;
    }
    std::vector<unsigned char> out(text.size());
    const int written = EVP_DecodeBlock(out.data(), Bytes(text), static_cast<int>(text.size()));
    const std::size_t padding = text.ends_with("==") ? 2 : text.ends_with('=') ? 1 : 0;
    if (written < 0 || static_cast<std::size_t>(written) != size + padding) {
        return std::nullopt;
    }
    return std::string(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(size));
}

bool IsSigned(std::string_view message, std::string_view signature, std::string_view key) {
    const std::unique_ptr<EVP_PKEY, Free> publicKey(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, Bytes(key), key.size()));
    const std::unique_ptr<EVP_MD_CTX, Free> context(EVP_MD_CTX_new());
    return publicKey && context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, publicKey.get()) == 1
           && EVP_DigestVerify(context.get(), Bytes(signature), signature.size(), Bytes(message), message.size()) == 1;
}

std::optional<std::string> Hash(std::string_view content) {
    std::vector<unsigned char> out(EVP_MAX_MD_SIZE);
    unsigned int size = 0;
    if (EVP_Digest(content.data(), content.size(), out.data(), &size, EVP_blake2b512(), nullptr) != 1) {
        return std::nullopt;
    }
    return std::string(out.begin(), out.begin() + size);
}

} // namespace

std::string ReleaseKey() { return SPARK3D_RELEASE_KEY; }

kernel::Result<std::string> CheckSignature(std::string_view content, std::string_view signature, std::string_view publicKey) {
    using Out = kernel::Result<std::string>;
    const auto key = FromBase64(publicKey, kKeyKind.size() + kIdSize + kKeySize);
    if (!key || !key->starts_with(kKeyKind)) {
        return Out::Failure("this copy of Spark Designer has no key to check downloads with");
    }
    const auto lines = Lines(signature);
    if (lines.size() < 4 || !lines[2].starts_with(kComment)) {
        return Out::Failure("the signature is damaged");
    }
    const auto first = FromBase64(lines[1], kHashedKind.size() + kIdSize + kSignatureSize);
    const auto second = FromBase64(lines[3], kSignatureSize);
    if (!first || !second || !first->starts_with(kHashedKind)) {
        return Out::Failure("the signature is damaged");
    }
    const std::string_view id = std::string_view(*first).substr(kHashedKind.size(), kIdSize);
    if (id != std::string_view(*key).substr(kKeyKind.size(), kIdSize)) {
        return Out::Failure("it was signed with another key");
    }
    const std::string_view raw = std::string_view(*key).substr(kKeyKind.size() + kIdSize);
    const std::string_view own = std::string_view(*first).substr(kHashedKind.size() + kIdSize);
    const auto hash = Hash(content);
    const std::string comment(lines[2].substr(kComment.size()));
    if (!hash || !IsSigned(*hash, own, raw) || !IsSigned(std::string(own) + comment, *second, raw)) {
        return Out::Failure("the signature is wrong");
    }
    return Out::Success(comment);
}

kernel::Result<std::map<std::string, std::string>> CheckSums(std::string_view sums, std::string_view signature,
                                                             std::string_view publicKey, std::string_view tag) {
    using Out = kernel::Result<std::map<std::string, std::string>>;
    const auto comment = CheckSignature(sums, signature, publicKey);
    if (!comment) {
        return Out::Failure(comment.error);
    }
    if (comment.value != "Spark Designer " + std::string(tag)) {
        return Out::Failure("the signature belongs to another version");
    }
    std::map<std::string, std::string> out;
    for (const auto line : Lines(sums)) {
        // As sha256sum writes it: the sum, a space, a space or a star, and the name
        const bool isSum = line.size() > kSumLetters + 2 && line[kSumLetters] == ' '
                           && std::ranges::all_of(line.substr(0, kSumLetters), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        if (!isSum || !out.emplace(line.substr(kSumLetters + 2), line.substr(0, kSumLetters)).second) {
            return Out::Failure("the list of checksums is damaged");
        }
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::services::updates
