#include "link_graph.hpp"

#include <algorithm>
#include <limits>
#include <set>

namespace spark3d::services::pdm {

namespace {

/// Stops at the largest number instead of starting again below zero.
std::int64_t Times(std::int64_t a, std::int64_t b) {
    if (a == kNotCounted || b == kNotCounted) {
        return a == 0 || b == 0 ? 0 : kNotCounted;
    }
    return a != 0 && b > std::numeric_limits<std::int64_t>::max() / a ? std::numeric_limits<std::int64_t>::max() : a * b;
}

std::int64_t Plus(std::int64_t a, std::int64_t b) {
    if (a == kNotCounted || b == kNotCounted) {
        return kNotCounted;
    }
    return a > std::numeric_limits<std::int64_t>::max() - b ? std::numeric_limits<std::int64_t>::max() : a + b;
}

} // namespace

LinkGraph::Item LinkGraph::ItemOf(Id file) const {
    auto row = db_.Query("SELECT version, state, deleted FROM files WHERE id = ?", file);
    if (!row.Next()) {
        throw VaultError("The file is no longer in the vault.");
    }
    return {row.Int(0), static_cast<State>(row.Int(1)), row.Int(2) != 0};
}

LinkGraph::Node LinkGraph::At(Id file, int version) const {
    if (version != 0) {
        return {file, version, true};
    }
    const Item item = ItemOf(file);
    return {file, item.version, item.state == State::Released || item.state == State::Obsolete};
}

int LinkGraph::ReleasedVersion(Id file) const {
    auto row = db_.Query("SELECT COALESCE(MAX(number), 0) FROM versions WHERE file = ? AND released = 1", file);
    row.Next();
    return row.Int(0);
}

bool LinkGraph::IsCurrent(const Node& node) const {
    const Item item = ItemOf(node.file);
    return !item.deleted && item.version == node.version;
}

LinkGraph::Node LinkGraph::PartOf(Id target, int stored, bool isFixed, Follow follow, int chosen) const {
    if (isFixed) {
        return {target, stored, true};
    }
    if (follow == Follow::Version) {
        return {target, chosen, true};
    }
    if (follow == Follow::Released) {
        if (const int released = ReleasedVersion(target); released != 0) {
            return {target, released, true};
        }
    }
    return At(target);
}

std::vector<LinkGraph::Use> LinkGraph::Uses(const Node& node) const {
    std::vector<Use> uses;
    auto rows = db_.Query("SELECT l.target, l.target_version, COALESCE(c.quantity, -1), COALESCE(f.follow, 0), COALESCE(f.version, 0) "
                          "FROM versions v JOIN links l ON l.version = v.id "
                          "LEFT JOIN link_counts c ON c.version = l.version AND c.target = l.target "
                          "LEFT JOIN follows f ON f.file = v.file AND f.target = l.target WHERE v.file = ? AND v.number = ? ORDER BY l.target",
                          node.file, static_cast<Id>(node.version));
    while (rows.Next()) {
        const auto follow = node.isFixed ? Follow::Version : static_cast<Follow>(rows.Int(3));
        uses.push_back({PartOf(rows.Number(0), rows.Int(1), node.isFixed, follow, rows.Int(4)), rows.Number(2), follow});
    }
    return uses;
}

std::vector<LinkGraph::User> LinkGraph::Users(Id file) const {
    std::vector<User> users;
    auto rows = db_.Query("SELECT v.file, v.number, l.target_version, COALESCE(c.quantity, -1), COALESCE(w.follow, 0), COALESCE(w.version, 0), "
                          "f.version, f.state FROM links l JOIN versions v ON v.id = l.version JOIN files f ON f.id = v.file "
                          "LEFT JOIN link_counts c ON c.version = l.version AND c.target = l.target "
                          "LEFT JOIN follows w ON w.file = v.file AND w.target = l.target WHERE l.target = ? ORDER BY v.file, v.number",
                          file);
    while (rows.Next()) {
        const auto state = static_cast<State>(rows.Int(7));
        const bool isFixed = rows.Int(1) != rows.Int(6) || state == State::Released || state == State::Obsolete;
        const auto follow = isFixed ? Follow::Version : static_cast<Follow>(rows.Int(4));
        users.push_back({{rows.Number(0), rows.Int(1), isFixed}, PartOf(file, rows.Int(2), isFixed, follow, rows.Int(5)).version, rows.Number(3), follow});
    }
    return users;
}

std::vector<Id> LinkGraph::Loop(Id file) const {
    std::vector<Node> open{At(file)};
    std::vector<std::size_t> from{0};
    std::set<Node> seen{open.front()};
    for (std::size_t next = 0; next < open.size(); ++next) {
        for (const auto& use : Uses(open[next])) {
            // Also the latest version, which the part has as soon as something follows it.
            for (const Node& part : {use.part, At(use.part.file)}) {
                if (part.file == file) {
                    std::vector<Id> way{file};
                    for (std::size_t at = next; at != 0; at = from[at]) {
                        way.push_back(open[at].file);
                    }
                    way.push_back(file);
                    std::ranges::reverse(way);
                    return way;
                }
                if (seen.insert(part).second) {
                    open.push_back(part);
                    from.push_back(next);
                }
            }
        }
    }
    return {};
}

std::vector<LinkGraph::Clash> LinkGraph::Clashes(const Node& top) const {
    std::vector<Clash> clashes;
    std::map<Id, std::pair<int, Id>> versions;
    std::vector<Node> open{top};
    std::set<Node> seen{top};
    for (std::size_t next = 0; next < open.size(); ++next) {
        const Id holder = open[next].file;
        for (const auto& use : Uses(open[next])) {
            const auto [known, isNew] = versions.try_emplace(use.part.file, use.part.version, holder);
            if (!isNew && known->second.first != use.part.version) {
                clashes.push_back({use.part.file, known->second, {use.part.version, holder}});
            }
            if (seen.insert(use.part).second) {
                open.push_back(use.part);
            }
        }
    }
    return clashes;
}

Walk WalkDown(const LinkGraph& graph, const LinkGraph::Node& top) {
    Walk walk{{top}, {}};
    std::map<LinkGraph::Node, int> places{{top, 0}};
    for (std::size_t next = 0; next < walk.nodes.size(); ++next) {
        for (const auto& use : graph.Uses(LinkGraph::Node(walk.nodes[next]))) {
            const auto [place, isNew] = places.try_emplace(use.part, static_cast<int>(walk.nodes.size()));
            if (isNew) {
                walk.nodes.push_back(use.part);
            }
            walk.links.push_back({static_cast<int>(next), place->second, use.quantity});
        }
    }
    return walk;
}

Walk WalkUp(const LinkGraph& graph, Id file) {
    // Every version of the file counts, and above it only what holds exactly the version below.
    std::vector<LinkGraph::Node> nodes{graph.At(file)};
    std::vector<StructureLink> links;
    std::map<std::pair<Id, int>, int> places;
    for (std::size_t next = 0; next < nodes.size(); ++next) {
        const auto node = nodes[next];
        for (const auto& user : graph.Users(node.file)) {
            if (user.node.file == file || (next != 0 && user.part != node.version)) {
                continue;
            }
            const auto [place, isNew] = places.try_emplace({user.node.file, user.node.version}, static_cast<int>(nodes.size()));
            if (isNew) {
                nodes.push_back(user.node);
            }
            links.push_back({place->second, static_cast<int>(next), user.quantity});
        }
    }
    // Old versions that nothing holds any more are only history. Newer items lie above older ones, but not always.
    std::vector<std::vector<int>> below(nodes.size());
    for (const auto& link : links) {
        below[static_cast<std::size_t>(link.parent)].push_back(link.part);
    }
    std::vector<bool> isKept(nodes.size(), false);
    std::vector<std::size_t> open;
    const auto keep = [&](std::size_t i) {
        if (!isKept[i]) {
            isKept[i] = true;
            open.push_back(i);
        }
    };
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        if (graph.IsCurrent(nodes[i])) {
            keep(i);
        }
    }
    while (!open.empty()) {
        const auto at = open.back();
        open.pop_back();
        for (const int part : below[at]) {
            keep(static_cast<std::size_t>(part));
        }
    }
    isKept[0] = true;
    Walk walk;
    std::vector<int> moved(nodes.size(), -1);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (isKept[i]) {
            moved[i] = static_cast<int>(walk.nodes.size());
            walk.nodes.push_back(nodes[i]);
        }
    }
    for (const auto& link : links) {
        const int parent = moved[static_cast<std::size_t>(link.parent)];
        const int part = moved[static_cast<std::size_t>(link.part)];
        if (parent >= 0 && part >= 0) {
            walk.links.push_back({parent, part, link.quantity});
        }
    }
    return walk;
}

std::vector<std::int64_t> Totals(std::size_t items, const std::vector<StructureLink>& links) {
    std::vector<std::vector<const StructureLink*>> below(items);
    std::vector<int> waits(items, 0);
    for (const auto& link : links) {
        below[static_cast<std::size_t>(link.parent)].push_back(&link);
        ++waits[static_cast<std::size_t>(link.part)];
    }
    std::vector<std::int64_t> totals(items, 0);
    std::vector<std::size_t> ready;
    if (items != 0 && waits[0] == 0) {
        totals[0] = 1;
        ready.push_back(0);
    }
    // An item is counted once everything that holds it is, however many ways lead there.
    for (std::size_t next = 0; next < ready.size(); ++next) {
        for (const auto* link : below[ready[next]]) {
            const auto part = static_cast<std::size_t>(link->part);
            totals[part] = Plus(totals[part], Times(totals[ready[next]], link->quantity));
            if (--waits[part] == 0) {
                ready.push_back(part);
            }
        }
    }
    if (ready.size() != items) {
        throw VaultError("This assembly contains itself, so its parts cannot be counted. Take it out of its own parts, and check them in.");
    }
    return totals;
}

} // namespace spark3d::services::pdm
