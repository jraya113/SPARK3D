#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Every part and assembly of a file has a revision of its own. Once one was released, the file remembers the revision and
// what the document was like. As long as the document differs from that, it has the next revision. An assembly differs
// when a part of the same file does, and an item when its drawing does. So a revision goes up once, however often the file
// is saved and however many parts change, and it goes back when the changes are undone.
namespace spark3d::package {

class Container;
class Reader;

/// Beside the main entry of a document that was released
inline constexpr std::string_view kReleasedEntry = "released.json";

/// "B" after "A". Leaves out I, O, Q, S, X and Z, as ASME Y14.35 does, and counts on from a number.
[[nodiscard]] std::string NextRevision(std::string_view revision);

struct Revision {
    std::string now;      // Empty when nobody gave it one
    std::string released; // Empty when it was never released
    bool isChanged = false; // Since it was released
};
/// By the places as in Place::inside. A drawing has the revision of the part or assembly that it shows first, when that is in
/// the same file.
[[nodiscard]] std::map<std::string, Revision> RevisionsIn(const std::filesystem::path& file);

/// What a part or assembly that was released says of its revision. Empty for all other documents. Quick, for one document.
[[nodiscard]] std::string RevisionOfReleased(const std::filesystem::path& address);
[[nodiscard]] std::string RevisionOfReleased(const Reader& document);

/// Stands for a part or assembly with everything of its own file that belongs to it. Not for how it is looked at, and
/// not for its revision. Empty when there is no such document.
[[nodiscard]] std::string ContentAt(const std::filesystem::path& address);
/// The same for a file that is in memory. `whole` is the reader of all of it, and `inside` as Place::inside.
[[nodiscard]] std::string ContentIn(const Reader& whole, std::string_view inside);

/// Gives the changed parts and assemblies of the file the next revision, and the others the one that was released.
/// One that somebody typed in stays. False when the memory is not enough.
[[nodiscard]] bool RaiseRevisions(Container& container);

/// The documents that are as they were released. Pass them to KeepUnchanged after a change that is none of the design, such as
/// another name for the file of a part. They then still count as released. False when the memory is not enough.
[[nodiscard]] std::vector<std::string> UnchangedIn(const Container& container);
[[nodiscard]] bool KeepUnchanged(Container& container, const std::vector<std::string>& documents);

/// Releases a part or assembly with everything of its file that it uses. One without a revision gets "A".
/// With a drawing, what it shows is released. `revision` is for the document itself when somebody else decides on it, such as
/// a vault. Gives what went wrong, or nothing.
[[nodiscard]] std::string Release(const std::filesystem::path& address, const std::string& revision = {});

} // namespace spark3d::package
