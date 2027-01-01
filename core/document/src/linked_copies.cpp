#include "linked_copies.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/revisions.hpp"
#include "spark3d/package/sha256.hpp"
#include "spark3d/process/temporary_folder.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <system_error>
#include <utility>

namespace spark3d::document {

namespace {

constexpr std::string_view kFolder = "linked/";

bool IsOtherFile(const FeatureNode& f, const std::filesystem::path& own) {
    return !f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile) && package::FileOf(ComponentPath(f.componentFile)) != own;
}

/// The checksums are names of files here, and the texts come from a file that somebody else made.
bool IsChecksum(const std::string& text) {
    return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

bool HasCopies(const std::vector<FeatureNode>& features, const std::optional<package::Reader>& saved) {
    if (std::any_of(features.begin(), features.end(), [](const auto& f) { return !f.componentCopy.empty(); })) {
        return true;
    }
    const auto names = saved ? saved->Names() : std::vector<std::string>{};
    return std::any_of(names.begin(), names.end(), [](const auto& name) { return name.starts_with(kFolder); });
}

std::optional<std::string> CopyOf(const FeatureNode& f, const std::optional<package::Reader>& saved) {
    if (saved) {
        auto same = saved->Read(CopyEntry(f.componentContent));
        const auto copy = same ? package::Reader::Open(*same) : std::nullopt;
        // Releasing a part changes nothing in it, but the copy has to say its revision.
        if (copy && !(f.component && IsAsRead(*f.component) &&
                      package::RevisionOfReleased(PresentPath(f.componentFile)) != package::RevisionOfReleased(*copy))) {
            return same;
        }
    }
    auto copy = !f.componentCopy.empty()              ? ReadBytes(ComponentPath(f.componentCopy))
                : f.component && IsAsRead(*f.component) ? PackAlone(f.componentFile)
                                                        : kernel::Result<std::string>::Failure({});
    return copy ? std::optional(std::move(copy.value)) : std::nullopt; // The document then uses the file as it is.
}

/// Puts a copy where it can be read like any other file. All documents of this program share it.
std::string Unpack(const package::Reader& entries, const std::string& content, const std::string& name) {
    static std::mutex mutex;
    static const process::TemporaryFolder folder("spark3d_linked");
    const std::scoped_lock lock(mutex);
    if (folder.Path().empty()) {
        return {};
    }
    const auto bytes = entries.Read(CopyEntry(content));
    if (!bytes) {
        return {};
    }
    // Not by the content, because the same part can be there before and after its release.
    const auto path = folder.Path() / package::Sha256(*bytes) / ComponentPath(name + std::string(package::kEnding));
    std::error_code failed;
    if (!std::filesystem::exists(path, failed)) {
        std::filesystem::create_directories(path.parent_path(), failed);
        if (failed || !package::WriteSafely(path, *bytes, package::Backup::None).empty()) {
            return {};
        }
    }
    return ComponentFileName(path);
}

} // namespace

std::string CopyEntry(const std::string& content) {
    return std::string(kFolder) + content + std::string(package::kEnding);
}

std::vector<package::Entry> NoteLinkedParts(std::vector<FeatureNode>& features, const std::filesystem::path& path, LinkedCopies copies) {
    const auto own = package::FileOf(ComponentPath(ComponentFileName(path)));
    const auto saved = package::IsThere(path) ? package::OpenAt(path) : std::nullopt;
    const bool keeps = copies == LinkedCopies::Keep || (copies == LinkedCopies::AsBefore && HasCopies(features, saved));
    std::map<std::string, package::Entry> entries; // By their names, so that the order of the features does not matter
    for (auto& f : features) {
        if (!IsOtherFile(f, own)) {
            f.componentContent.clear();
            continue;
        }
        if (f.component && IsAsRead(*f.component)) { // Otherwise it is still the one from before.
            f.componentContent = package::ContentAt(PresentPath(f.componentFile));
        }
        const auto name = CopyEntry(f.componentContent);
        if (!keeps || f.componentContent.empty() || entries.contains(name)) {
            continue;
        }
        if (auto copy = CopyOf(f, saved)) {
            entries.emplace(name, package::Entry{name, std::move(*copy)});
        }
    }
    std::vector<package::Entry> out;
    for (auto& [name, entry] : entries) {
        out.push_back(std::move(entry));
    }
    return out;
}

void UseCopies(std::vector<FeatureNode>& features, const package::Reader& entries, const std::filesystem::path& path) {
    std::optional<bool> takesFiles; // Asked only when it matters
    for (auto& f : features) {
        if (f.componentFile.empty() || !IsChecksum(f.componentContent) || !entries.Has(CopyEntry(f.componentContent)) ||
            package::ContentAt(PresentPath(f.componentFile)) == f.componentContent) {
            continue;
        }
        if (package::IsThere(PresentPath(f.componentFile))) {
            takesFiles = takesFiles ? takesFiles : TakesPartsFromFiles(path);
            if (*takesFiles) {
                continue;
            }
        }
        const auto name = PresentPath(f.componentFile).stem().u8string();
        f.componentCopy = Unpack(entries, f.componentContent, {name.begin(), name.end()});
    }
}

} // namespace spark3d::document
