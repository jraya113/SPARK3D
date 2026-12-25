#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

/// Product data management (PDM): a vault on a server that keeps every version of every model.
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

struct FolderInfo {
    Id id = 0;
    Id parent = 0; // 0 for a folder at the top
    std::string name;
};

using Properties = std::map<std::string, std::string>; // Such as "Material"
/// The property that says whether a model is a part or an assembly, with its values.
inline constexpr const char* kTypeProperty = "Type";
inline constexpr const char* kPartType = "Part";
inline constexpr const char* kAssemblyType = "Assembly";

struct FileInfo {
    Id id = 0;
    Id folder = 0; // 0 is the top of the vault
    std::string name;
    std::string path; // From the top of the vault, with the name
    int version = 0;  // The latest one
    std::string content; // SHA-256 of the latest version
    std::int64_t size = 0;
    State state = State::InWork;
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

/// A file that another one is made of, or is used in.
struct Link {
    Id file = 0;
    std::string path;
    int version = 0; // The one that was used
    int latest = 0;
    State state = State::InWork;
    std::string revision;
};

struct Event {
    std::int64_t time = 0;
    std::string user;
    std::string action;
    std::string detail;
};

struct FileDetails {
    FileInfo file;
    std::vector<VersionInfo> versions; // Newest first
    std::vector<Link> uses;
    std::vector<Link> usedIn;
    std::vector<Event> history; // Newest first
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
};

struct Commit {
    std::vector<CommitItem> items;
    std::string comment;
    bool keepCheckedOut = false;
    std::string computer;
};

/// One file to fetch, so that a model can be opened.
struct FetchItem {
    Id file = 0;
    std::string path;
    int version = 0;
    std::string content;
    std::int64_t size = 0;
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
