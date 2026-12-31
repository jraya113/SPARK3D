#include "workspace_files.hpp"

#include "content_hash.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

#include <system_error>

namespace spark3d::services::pdm::files {

namespace fs = std::filesystem;

std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

fs::path FromUtf8(const std::string& text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

QString Name(const fs::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::string KeyOf(const std::string& text) {
    return QString::fromStdString(text).normalized(QString::NormalizationForm_C).toCaseFolded().toStdString();
}

std::string HashOf(const fs::path& path) {
    const auto hash = TryHashOf(path);
    if (!hash) {
        QFile file(Name(path)); // Knows the reason
        static_cast<void>(file.open(QIODevice::ReadOnly));
        throw VaultError(Utf8(path) + " cannot be read. " + file.errorString().toStdString());
    }
    return *hash;
}

void SetWritable(const fs::path& path, bool writable) {
    std::error_code failed;
    fs::permissions(path, writable ? fs::perms::owner_write : fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    writable ? fs::perm_options::add : fs::perm_options::remove, failed);
}

void Remove(const fs::path& path) {
    std::error_code failed;
    SetWritable(path, true); // Windows does not delete a read-only file.
    fs::remove(path, failed);
}

void Replace(const fs::path& from, const fs::path& to) {
    std::error_code failed;
    if (fs::exists(to, failed)) {
        SetWritable(to, true);
    }
    fs::rename(from, to, failed);
    if (failed) {
        const std::string reason = failed.message();
        Remove(from);
        throw VaultError(Utf8(to) + " cannot be replaced. Close other programs that use it. " + reason);
    }
}

void MakeFolder(const fs::path& folder) {
    std::error_code failed;
    fs::create_directories(folder, failed);
    if (!fs::is_directory(folder, failed)) {
        throw VaultError("The folder " + Utf8(folder) + " could not be made.");
    }
}

bool IsInside(const fs::path& path, const fs::path& folder) {
    const fs::path relative = path.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != fs::path("..");
}

std::pair<std::int64_t, std::int64_t> StampOf(const fs::path& file) {
    const QFileInfo info(Name(file));
    return info.exists() ? std::pair<std::int64_t, std::int64_t>{info.lastModified().toMSecsSinceEpoch(), info.size()} : std::pair<std::int64_t, std::int64_t>{};
}

} // namespace spark3d::services::pdm::files
