#include "spark3d/document/part_drafts.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/documents.hpp"

#include <functional>
#include <utility>

namespace spark3d::document {

namespace {

std::string PlaceOf(const std::string& file) {
    return generators::IsLibraryKey(file) ? file : ComponentFileName(PresentPath(file));
}

} // namespace

void PartDrafts::Put(const std::string& file, DocumentState state) {
    const std::string place = PlaceOf(file);
    // Never the stamp of a file, as far as anyone can tell, and never the one of an earlier draft.
    const auto stamp = static_cast<std::uint64_t>(std::hash<std::string>{}("draft " + std::to_string(++counter_) + " " + place));
    const auto [entry, isNew] = entries_.try_emplace(place);
    if (isNew) {
        entry->second.fileStamp = package::StampOf(PresentPath(file));
    }
    entry->second.state = std::make_shared<const DocumentState>(std::move(state));
    entry->second.stamp = stamp;
}

void PartDrafts::Drop(const std::string& file) {
    if (!entries_.empty()) {
        entries_.erase(PlaceOf(file));
    }
}

std::shared_ptr<const DocumentState> PartDrafts::Find(const std::string& file) const {
    if (entries_.empty()) {
        return nullptr; // Asked for every part of large assemblies
    }
    const auto found = entries_.find(PlaceOf(file));
    return found == entries_.end() ? nullptr : found->second.state;
}

bool PartDrafts::HasFileChanged(const std::string& file) const {
    const auto found = entries_.find(PlaceOf(file));
    if (found == entries_.end()) {
        return false;
    }
    const auto now = package::StampOf(PresentPath(file));
    return now && found->second.fileStamp && *now != *found->second.fileStamp; // Saving brings a file back that is gone.
}

std::vector<std::string> PartDrafts::Files() const {
    std::vector<std::string> out;
    for (const auto& [file, entry] : entries_) {
        out.push_back(file);
    }
    return out;
}

std::optional<std::uint64_t> PartDrafts::StampOf(const std::string& file) const {
    if (!entries_.empty()) {
        if (const auto found = entries_.find(PlaceOf(file)); found != entries_.end()) {
            return found->second.stamp;
        }
    }
    return package::StampOf(PresentPath(file));
}

} // namespace spark3d::document
