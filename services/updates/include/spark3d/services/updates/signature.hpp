#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <string>
#include <string_view>

namespace spark3d::services::updates {

/// The file with the SHA-256 of every package of a release, and its signature
inline constexpr const char* kSumsFile = "SHA256SUMS";
inline constexpr const char* kSignatureFile = "SHA256SUMS.minisig";

/// The public key of the releases, which is part of the program. Empty until there is one: then nothing can be checked,
/// and SPARK3D only says where a new version is.
[[nodiscard]] std::string ReleaseKey();

/// Checks a signature in the format of minisign (https://jedisct1.github.io/minisign): an Ed25519 signature of the
/// BLAKE2b hash of `content`, and one of the comment. Returns the comment that the signature protects.
[[nodiscard]] kernel::Result<std::string> CheckSignature(std::string_view content, std::string_view signature, std::string_view publicKey);

/// The same for the checksums of the release `tag`. An old signed list must not pass as that of a newer version, so its
/// comment has to name the release. Returns the SHA-256 in small letters under the name of each package.
[[nodiscard]] kernel::Result<std::map<std::string, std::string>> CheckSums(std::string_view sums, std::string_view signature,
                                                                         std::string_view publicKey, std::string_view tag);

} // namespace spark3d::services::updates
