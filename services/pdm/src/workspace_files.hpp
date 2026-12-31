#pragma once

#include <QString>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

/// Small helpers for the copies on this computer. Paths are UTF-8 with "/". They throw VaultError.
namespace spark3d::services::pdm::files {

[[nodiscard]] std::string Utf8(const std::filesystem::path& path);
[[nodiscard]] std::filesystem::path FromUtf8(const std::string& text);
[[nodiscard]] QString Name(const std::filesystem::path& path);
/// Equal for names that are the same file on Windows.
[[nodiscard]] std::string KeyOf(const std::string& text);
[[nodiscard]] std::string HashOf(const std::filesystem::path& path);
/// Read-only reminds every program, also those that know nothing of the vault.
void SetWritable(const std::filesystem::path& path, bool writable);
void Remove(const std::filesystem::path& path);
/// Puts `from` in the place of `to`.
void Replace(const std::filesystem::path& from, const std::filesystem::path& to);
void MakeFolder(const std::filesystem::path& folder);
[[nodiscard]] bool IsInside(const std::filesystem::path& path, const std::filesystem::path& folder);
/// Time and size, or zeros when the file is not there.
[[nodiscard]] std::pair<std::int64_t, std::int64_t> StampOf(const std::filesystem::path& file);

} // namespace spark3d::services::pdm::files
