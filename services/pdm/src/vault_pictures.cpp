// The small pictures in the lists. They are known by the contents that they show, and nothing depends on them.
#include "vault_impl.hpp"

namespace spark3d::services::pdm {

namespace {

constexpr std::size_t kMostText = 48 * 1024;
constexpr const char* kPngStart = "iVBORw0KGgo"; // The first bytes of every PNG file, as Base64

} // namespace

void Vault::Impl::StorePicture(const std::string& content, const std::string& picture) {
    if (picture.starts_with(kPngStart) && picture.size() <= kMostText) {
        db.Run("INSERT OR IGNORE INTO pictures (content, picture) VALUES (?, ?)", content, picture);
    }
}

std::map<Id, std::string> Vault::Pictures(const std::vector<Id>& files) const {
    std::map<Id, std::string> pictures;
    for (const Id file : files) {
        auto row = impl_->db.Query("SELECT p.picture FROM files f JOIN versions v ON v.file = f.id AND v.number = f.version "
                                   "JOIN pictures p ON p.content = v.content WHERE f.id = ?", file);
        if (row.Next()) {
            pictures.emplace(file, row.Text(0));
        }
    }
    return pictures;
}

void Vault::StorePictures(const User& by, const std::map<std::string, std::string>& pictures) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const auto& [content, picture] : pictures) {
        if (HasContent(content)) {
            impl_->StorePicture(content, picture);
        }
    }
    all.Commit();
}

} // namespace spark3d::services::pdm
