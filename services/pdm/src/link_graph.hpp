#pragma once

#include "database.hpp"
#include "spark3d/services/pdm/vault_types.hpp"

#include <map>
#include <utility>
#include <vector>

namespace spark3d::services::pdm {

/// Which versions of which files hold each other. It asks the database each time, so it always sees the present state.
class LinkGraph {
public:
    explicit LinkGraph(Database& database) : db_(database) {}

    /// A version of a file. `isFixed` when its parts are those that it was stored with, whatever is newer.
    struct Node {
        Id file = 0;
        int version = 0;
        bool isFixed = false;
        auto operator<=>(const Node&) const = default;
    };
    struct Use {
        Node part;
        std::int64_t quantity = kNotCounted;
        Follow follow = Follow::Latest;
    };
    struct User {
        Node node;
        int part = 0; // The version that it uses
        std::int64_t quantity = kNotCounted;
        Follow follow = Follow::Latest;
    };

    /// The latest version, or `version` as it was then.
    [[nodiscard]] Node At(Id file, int version = 0) const;
    [[nodiscard]] std::vector<Use> Uses(const Node& node) const;
    /// All versions of all files that use this one, with old and deleted ones.
    [[nodiscard]] std::vector<User> Users(Id file) const;
    /// The latest version of a file that was released, or 0.
    [[nodiscard]] int ReleasedVersion(Id file) const;
    /// Whether this is the latest version of a file that is not deleted.
    [[nodiscard]] bool IsCurrent(const Node& node) const;

    /// The way from the file back to itself, or nothing. It counts whatever versions lie on the way, because each of them
    /// can become the latest one.
    [[nodiscard]] std::vector<Id> Loop(Id file) const;
    /// Two versions of the same file in one assembly, or nothing.
    struct Clash {
        Id file = 0;
        std::pair<int, Id> first; // The version, and what holds it
        std::pair<int, Id> second;
    };
    [[nodiscard]] std::vector<Clash> Clashes(const Node& top) const;

private:
    struct Item {
        int version = 0;
        State state = State::InWork;
        bool deleted = false;
    };
    [[nodiscard]] Item ItemOf(Id file) const;
    [[nodiscard]] Node PartOf(Id target, int stored, bool isFixed, Follow follow, int chosen) const;

    Database& db_;
};

/// The walks behind the parts list and Where Used. Paths and names are left to the caller.
struct Walk {
    std::vector<LinkGraph::Node> nodes; // The file itself comes first
    std::vector<StructureLink> links;
};
[[nodiscard]] Walk WalkDown(const LinkGraph& graph, const LinkGraph::Node& top);
[[nodiscard]] Walk WalkUp(const LinkGraph& graph, Id file);
/// How many of each there are in one of the first item. Throws VaultError when something contains itself.
[[nodiscard]] std::vector<std::int64_t> Totals(std::size_t items, const std::vector<StructureLink>& links);

} // namespace spark3d::services::pdm
