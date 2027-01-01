#pragma once

#include "spark3d/document/document_state.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::document {

/// Parts as they are in memory, with changes that their files do not have yet: open in another tab, or changed from
/// an assembly. Whoever reads parts gets these in place of the files, so there is never a second version of a part.
/// Files are named as in FeatureNode::componentFile.
class PartDrafts {
public:
    void Put(const std::string& file, DocumentState state);
    void Drop(const std::string& file);
    /// Null when the file is all there is.
    [[nodiscard]] std::shared_ptr<const DocumentState> Find(const std::string& file) const;
    [[nodiscard]] std::vector<std::string> Files() const;
    /// Tells versions of the part apart, as package::StampOf does for files: of the draft, or else of the file.
    [[nodiscard]] std::optional<std::uint64_t> StampOf(const std::string& file) const;
    /// Something else has written the file since its draft was begun, so saving the draft would undo that.
    [[nodiscard]] bool HasFileChanged(const std::string& file) const;

private:
    struct Entry {
        std::shared_ptr<const DocumentState> state;
        std::uint64_t stamp = 0;
        std::optional<std::uint64_t> fileStamp; // Of the file that the draft began with
    };
    std::map<std::string, Entry> entries_; // By the place where the file is now
    std::uint64_t counter_ = 0;
};

} // namespace spark3d::document
