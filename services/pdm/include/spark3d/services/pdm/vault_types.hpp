#pragma once

#include "spark3d/package/file_names.hpp"
#include "spark3d/services/pdm/release_files.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

/// Product data management (PDM), called Spark Vault in the program: a vault on a server that keeps every version of every model.
/// All texts are UTF-8, all times are seconds since 1970, and paths in the vault use "/".
namespace spark3d::services::pdm {

using Id = std::int64_t;

/// Each role may do everything that the ones before it may. The values are saved.
enum class Role { Viewer = 0, Editor = 1, Approver = 2, Administrator = 3 };

/// Where a file is on its way to production. The values are saved.
enum class State { InWork = 0, InReview = 1, Released = 2, Obsolete = 3 };

[[nodiscard]] std::string NameOf(Role role);
[[nodiscard]] std::string NameOf(State state);

/// Something that the vault refuses, or that went wrong. The text is for the user.
class VaultError : public std::runtime_error {
public:
    enum class Kind { Refused, SignIn, Connection, Certificate };
    explicit VaultError(const std::string& text, Kind kind = Kind::Refused) : std::runtime_error(text), kind_(kind) {}
    [[nodiscard]] Kind What() const noexcept { return kind_; }

private:
    Kind kind_;
};

/// In place of a role in a folder: the user does not see its files.
inline constexpr int kNoAccess = -1;
/// The role that the user has in the whole vault.
inline constexpr int kAsElsewhere = -2;

struct FolderInfo {
    Id id = 0;
    Id parent = 0; // 0 for a folder at the top
    std::string name;
    int role = kAsElsewhere; // What this user is there: a Role, kNoAccess for a folder that only leads to others, or kAsElsewhere
    bool archived = false;   // Itself, or a folder around it
};

using Properties = std::map<std::string, std::string>; // Such as "Material"
inline constexpr const char* kNumberProperty = "Part number";
/// Of the other parts in the same file, with ", " between them
inline constexpr const char* kInnerNumbersProperty = "Part numbers inside";
/// Which version of its model a work instruction was made from. Not there when nobody knows
inline constexpr const char* kMadeFromProperty = "Made from version";
/// The property that says what a file of SPARK3D is, with its values. Drawings and presentations that an older version
/// stored do not have it.
inline constexpr const char* kTypeProperty = "Type";
inline constexpr const char* kPartType = "Part";
inline constexpr const char* kAssemblyType = "Assembly";
inline constexpr const char* kDrawingType = "Drawing";
inline constexpr const char* kPresentationType = "Presentation";

struct FileInfo;
/// What a file of the vault is, by that property, or by its name when it has none. None for files of other programs.
[[nodiscard]] package::OwnFile KindOf(const FileInfo& file);

struct FileInfo {
    Id id = 0;
    Id folder = 0; // 0 is the top of the vault
    std::string name;
    std::string path; // From the top of the vault, with the name
    int version = 0;  // The latest one
    std::string content; // SHA-256 of the latest version
    std::int64_t size = 0;
    State state = State::InWork;
    std::string stage; // The name of a state that the vault has besides, see Stage
    std::string revision;
    std::string checkedOutBy; // Empty when nobody has it checked out
    std::string checkedOutOn; // The computer
    std::int64_t checkedOutAt = 0;
    std::string changedBy;
    std::int64_t changedAt = 0;
    std::string comment;
    Properties properties;
    bool usesModels = false; // Of other parts and assemblies
    bool deleted = false;
};

struct VersionInfo {
    int number = 0;
    std::string revision;
    bool released = false;
    std::int64_t size = 0;
    std::string author;
    std::int64_t time = 0;
    std::string comment;
};

/// Which version of a part an assembly in work takes. A released one keeps the versions that it was released with.
enum class Follow {
    Latest,
    Released, // The newest version that was released
    Version   // Always the same one
};

/// How often an assembly holds a part, when nobody has counted yet.
inline constexpr std::int64_t kNotCounted = -1;

/// A file that another one is made of, or is used in.
struct Link {
    Id file = 0;
    std::string path;
    int version = 0; // The one that is used now
    int latest = 0;
    State state = State::InWork;
    std::string revision;
    std::int64_t quantity = kNotCounted; // 0 for a suppressed part, or a file that is no part, such as a table
    Follow follow = Follow::Latest;
    bool isFixed = false; // The assembly is released, so its parts no longer change
};

/// A version of a file in an assembly, or a standard part, which has no file.
struct StructureItem {
    Id file = 0;
    std::string path; // For a standard part, its key in the library
    int version = 0;
    int latest = 0;
    State state = State::InWork;
    std::string revision;
    std::string type;                 // See kTypeProperty
    std::int64_t total = kNotCounted; // In one of the whole assembly
    Properties properties{};          // Of this version, only in a parts list
};
/// Says that one item holds another. Both are places in the list of items.
struct StructureLink {
    int parent = 0;
    int part = 0;
    std::int64_t quantity = kNotCounted; // In one of the parent
};
/// What a file is made of, or everything that it ends up in, at all levels. Something that is used in several places is
/// there once, with a link for each place.
struct Structure {
    std::vector<StructureItem> items; // The file itself comes first
    std::vector<StructureLink> links;
    std::vector<int> notCounted; // Items whose parts nobody has counted yet
};
/// How often a version of an assembly holds each part, read from its file.
struct PartCounts {
    Id file = 0;
    int version = 0;
    std::map<std::string, int> parts;    // By path in the vault
    std::map<std::string, int> standard; // Standard parts, by key
};

/// Uploads that no version uses are deleted when they are this old.
inline constexpr int kDaysUnused = 7;

/// Contents that the vault needs and no longer has as they were.
struct StorageProblem {
    std::string content;
    std::string path; // Of a file that has them
    int version = 0;
    std::int64_t size = 0;
    bool isMissing = false; // Or damaged
};
/// How the stored contents are.
struct StorageReport {
    std::int64_t files = 0; // Contents that are needed. Equal ones are stored once
    std::int64_t bytes = 0;
    std::int64_t unchecked = 0; // Of those, not read since a month
    std::int64_t lastCheck = 0; // Seconds since 1970. 0 before the first one
    std::int64_t unused = 0;    // Uploads that no version uses, and that are old enough to delete
    std::int64_t unusedBytes = 0;
    std::vector<StorageProblem> problems;
};
/// How far a check has come.
struct StorageStep {
    std::int64_t since = 0; // Contents that were read after this are done
    std::int64_t done = 0;
    std::int64_t all = 0;
};
struct Cleaned {
    std::int64_t files = 0;
    std::int64_t bytes = 0;
};

struct Event {
    std::int64_t time = 0;
    std::string user;
    std::string action;
    std::string detail;
};

/// Something that happened in the vault.
struct VaultChange {
    Id id = 0;
    Id file = 0;      // 0 when it is about something else, such as a folder
    std::string path; // Where the file is now
    std::int64_t time = 0;
    std::string user;
    std::string action;
    std::string detail;
};
struct VaultChanges {
    Id last = 0; // Where to go on the next time
    std::vector<VaultChange> changes; // Oldest first
};

struct FileDetails {
    FileInfo file;
    std::vector<VersionInfo> versions; // Newest first
    std::vector<Link> uses;
    std::vector<Link> usedIn;
    std::vector<Event> history; // Newest first
    std::vector<ReleaseSet> releases{}; // Newest first
};

struct UserInfo {
    std::string name;
    Role role = Role::Viewer;
    bool active = true;
};

/// A file that is added to the vault or checked in.
struct CommitItem {
    Id file = 0;          // 0 adds a new file
    int baseVersion = 0;  // The version that the change started from
    std::string path;     // Where a new file goes. Missing folders are made
    std::string content;  // SHA-256 of the contents, which are uploaded first
    std::vector<std::string> uses; // Paths in the vault
    Properties properties;
    bool isCounted = false;                     // False from an older version of SPARK3D
    std::map<std::string, int> counts{};        // How often it holds each of the files that it uses
    std::map<std::string, int> standardParts{}; // By key in the library
    std::string picture{};                      // For the lists: a small PNG file as Base64, or nothing
};

struct Commit {
    std::vector<CommitItem> items;
    std::string comment;
    bool keepCheckedOut = false;
    std::string computer;
};

/// A model names its parts by their files. When one of them, or the model itself, got another name or folder since, the
/// contents still say `name`, and the part is at `path` in the vault now.
struct OldLink {
    std::string name; // Relative to the folder of the model, with "/"
    std::string path;
};

/// One file to fetch, so that a model can be opened.
struct FetchItem {
    Id file = 0;
    std::string path;
    int version = 0;
    std::string content;
    std::int64_t size = 0;
    std::vector<OldLink> links{}; // Those that have to be corrected in the copy
};

/// What someone wrote about a shared view in the web browser. Anyone with the link can, under any name.
struct ViewComment {
    Id id = 0;
    std::string name;
    std::string text;
    std::int64_t time = 0;
    std::string mark; // What was drawn on the view and where the camera was, as JSON of the web page
};

/// The server deletes a view this many days after its link has ended.
inline constexpr int kDaysAfterEnd = 30;

/// A look at a model that opens in a web browser. Whoever has the link sees it without a password.
struct SharedView {
    Id id = 0;
    std::string name;
    std::string author;
    std::int64_t time = 0;
    std::int64_t expires = 0; // 0 means never
    std::int64_t size = 0;
    std::string token; // The secret part of the link. Empty when the time of the view is over
    std::vector<ViewComment> comments; // Oldest first
};

/// What is known about the shape in the latest version of a file.
struct ShapeInfo {
    Id file = 0;
    std::string path;
    std::string content;
    std::int64_t size = 0;
    std::string shape; // As SPARK3D described it, or empty when nobody has yet
};

/// Says why a name cannot be used for a file or folder on every system, or nothing.
[[nodiscard]] std::optional<std::string> NameProblem(const std::string& name);
/// Splits a path and checks each name, so that no path leaves the vault or the folder of its copies.
/// Throws VaultError.
[[nodiscard]] std::vector<std::string> PathParts(const std::string& path);
/// The next revision letter. ASME Y14.35 leaves out I, O, Q, S, X and Z.
[[nodiscard]] std::string NextRevision(const std::string& revision);

} // namespace spark3d::services::pdm
