#include "spark3d/services/updates/release.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace spark3d::services::updates {

namespace {

using json = nlohmann::json;

constexpr std::string_view kHome = "https://github.com/jraya113/SPARK3D/releases/";

std::string Text(const json& object, const char* name) {
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool Is(const json& object, const char* name) {
    const auto found = object.find(name);
    return found != object.end() && found->is_boolean() && found->get<bool>();
}

std::vector<Package> PackagesOf(const json& release) {
    std::vector<Package> out;
    const auto assets = release.find("assets");
    if (assets == release.end() || !assets->is_array()) {
        return out;
    }
    for (const auto& asset : *assets) {
        if (!asset.is_object()) {
            continue;
        }
        const auto size = asset.find("size");
        Package package{Text(asset, "name"), Text(asset, "browser_download_url"), size != asset.end() && size->is_number_integer() ? size->get<long long>() : 0};
        if (!package.name.empty() && package.size > 0 && package.url.starts_with(kHome)) {
            out.push_back(std::move(package));
        }
    }
    return out;
}

} // namespace

const Package* Release::Find(std::string_view name) const {
    const auto found = std::ranges::find(packages, name, &Package::name);
    return found == packages.end() ? nullptr : &*found;
}

std::string PackageName(Kind kind, std::string_view tag) {
    const std::string start = "Spark-Designer-" + std::string(tag);
    switch (kind) {
    case Kind::WindowsSetup:
        return start + "-windows-x64-setup.exe";
    case Kind::WindowsFolder:
        return start + "-windows-x64.zip";
    case Kind::DebPackage:
        return start + "-linux-x64.deb";
    case Kind::RpmPackage:
        return start + "-linux-x64.rpm";
    case Kind::ArchPackage:
        return start + "-linux-x64.pkg.tar.zst";
    case Kind::AppImage:
        return start + "-linux-x64.AppImage";
    case Kind::LinuxFolder:
        return start + "-linux-x64.tar.gz";
    case Kind::Other:
        break;
    }
    return {};
}

kernel::Result<std::vector<Release>> ReadReleases(std::string_view text) {
    using Out = kernel::Result<std::vector<Release>>;
    const json list = json::parse(text, nullptr, false);
    if (!list.is_array()) {
        return Out::Failure("GitHub sent an answer that Spark Designer cannot read");
    }
    std::vector<Release> releases;
    for (const auto& entry : list) {
        if (!entry.is_object() || Is(entry, "draft")) {
            continue;
        }
        Release release;
        release.tag = Text(entry, "tag_name");
        const auto version = ReadVersion(release.tag);
        // Releases of the libraries, such as CalculiX, have other names. One that is marked as a review version has to be one.
        if (!version || !release.tag.starts_with('v') || (Is(entry, "prerelease") && !version->IsReview())) {
            continue;
        }
        release.version = *version;
        release.notes = Text(entry, "body");
        release.page = std::string(kHome) + "tag/" + release.tag;
        release.packages = PackagesOf(entry);
        releases.push_back(std::move(release));
    }
    return Out::Success(std::move(releases));
}

const Release* NewerThan(const Version& current, const std::vector<Release>& releases, Channel channel) {
    const Release* newest = nullptr;
    for (const auto& release : releases) {
        const bool isWanted = channel == Channel::Review || !release.version.IsReview();
        if (isWanted && release.version > current && (newest == nullptr || release.version > newest->version)) {
            newest = &release;
        }
    }
    return newest;
}

} // namespace spark3d::services::updates
