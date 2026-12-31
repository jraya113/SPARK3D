#include "vault_impl.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

/// What holds what: the parts list, Where Used, and the versions that an assembly takes of its parts.
namespace spark3d::services::pdm {

namespace {

constexpr int kMostOfOne = 1'000'000; // Of a part in one assembly, so that a damaged file does no harm
constexpr std::size_t kLongestWay = 8; // Files to name in a message

/// The name without the folders and the ending.
std::string ShortName(const std::string& path) {
    const auto start = path.rfind('/') + 1; // 0 without any
    const auto end = path.rfind('.');
    return path.substr(start, end == std::string::npos || end <= start ? std::string::npos : end - start);
}

/// Also of a file that an older version stored without the property
std::string TypeOf(const FileInfo& file) {
    switch (KindOf(file)) {
    case package::OwnFile::None: return {};
    case package::OwnFile::Assembly: return kAssemblyType;
    case package::OwnFile::Drawing: return kDrawingType;
    case package::OwnFile::Presentation: return kPresentationType;
    default: return kPartType;
    }
}

} // namespace

Id Vault::Impl::RepeatVersion(const User& by, Id file, Id version, const std::string& comment) {
    auto content = db.Query("SELECT content, size FROM versions WHERE id = ?", version);
    content.Next();
    const Id row = AddVersion(by, file, content.Text(0), content.Number(1), comment);
    db.Run("INSERT INTO properties SELECT ?, name, value FROM properties WHERE version = ?", row, version);
    db.Run("INSERT INTO links SELECT ?, target, target_version FROM links WHERE version = ?", row, version);
    db.Run("INSERT INTO link_counts SELECT ?, target, quantity FROM link_counts WHERE version = ?", row, version);
    db.Run("INSERT INTO link_names SELECT ?, target, name FROM link_names WHERE version = ?", row, version);
    db.Run("INSERT INTO standard_parts SELECT ?, key, quantity FROM standard_parts WHERE version = ?", row, version);
    db.Run("INSERT INTO counted_versions SELECT ? FROM counted_versions WHERE version = ?", row, version);
    return row;
}

void Vault::Impl::StoreCounts(Id version, const std::map<std::string, int>& parts, const std::map<std::string, int>& standard) {
    std::map<std::string, int> counts;
    for (const auto& [path, count] : parts) {
        counts[KeyOf(path)] = std::clamp(count, 0, kMostOfOne);
    }
    // By the parts that the version has, so that nothing else gets in.
    auto links = db.Query("SELECT l.target FROM links l WHERE l.version = ?", version);
    while (links.Next()) {
        if (const auto count = counts.find(KeyOf(File(links.Number(0)).path)); count != counts.end()) {
            db.Run("INSERT OR REPLACE INTO link_counts (version, target, quantity) VALUES (?, ?, ?)", version, links.Number(0),
                   static_cast<Id>(count->second));
        }
    }
    for (const auto& [key, count] : standard) {
        if (count > 0 && !key.empty() && key.size() <= 500) {
            db.Run("INSERT OR REPLACE INTO standard_parts (version, key, quantity) VALUES (?, ?, ?)", version, key,
                   static_cast<Id>(std::min(count, kMostOfOne)));
        }
    }
    db.Run("INSERT OR IGNORE INTO counted_versions (version) VALUES (?)", version);
}

void Vault::Impl::NeedNoLoop(const std::vector<Id>& files) const {
    if (rules < 2) {
        return;
    }
    for (const Id file : files) {
        const auto way = graph.Loop(file);
        if (way.empty()) {
            continue;
        }
        std::string text;
        for (std::size_t i = 0; i < way.size(); ++i) {
            if (way.size() > kLongestWay && i == kLongestWay / 2) {
                text += ", which holds others, and one of them holds ";
                i = way.size() - kLongestWay / 2;
            } else if (i != 0) {
                text += i == 1 ? " holds " : ", which holds ";
            }
            text += ShortName(File(way[i]).path);
        }
        throw VaultError(File(file).path + " would contain itself: " + text + ". Take one of them out of the other first.");
    }
}

void Vault::Impl::BeAtVersion(FileInfo& f, const LinkGraph::Node& node) const {
    if (!node.isFixed && node.version == f.version) {
        return;
    }
    auto row = db.Query("SELECT revision, released FROM versions WHERE id = ?", VersionRow(node.file, node.version));
    row.Next();
    f.revision = row.Text(0);
    if (f.state != State::Obsolete && (row.Int(1) != 0 || node.version != f.version)) {
        f.state = row.Int(1) != 0 ? State::Released : State::InWork;
    }
}

std::vector<Link> Vault::Impl::Uses(Id file) const {
    std::vector<Link> links;
    const auto node = graph.At(file);
    for (const auto& use : graph.Uses(node)) {
        FileInfo f = File(use.part.file);
        BeAtVersion(f, use.part);
        links.push_back({f.id, f.path, use.part.version, f.version, f.state, f.revision, use.quantity, use.follow, node.isFixed});
    }
    std::ranges::sort(links, {}, &Link::path);
    return links;
}

std::vector<Link> Vault::Impl::UsedIn(Id file) const {
    std::vector<Link> links;
    for (const auto& user : graph.Users(file)) {
        if (graph.IsCurrent(user.node)) {
            const FileInfo f = File(user.node.file);
            links.push_back({f.id, f.path, user.part, f.version, f.state, f.revision, user.quantity, user.follow, user.node.isFixed});
        }
    }
    std::ranges::sort(links, {}, &Link::path);
    return links;
}

void Vault::Impl::ReleaseAsBefore(const FileInfo& f, const std::set<Id>& together) {
    const Id row = VersionRow(f.id, f.version);
    auto links = db.Query("SELECT target FROM links WHERE version = ?", row);
    while (links.Next()) {
        const FileInfo part = File(links.Number(0));
        if (part.state != State::Released && !together.contains(part.id)) {
            throw VaultError(f.path + " uses " + part.path + ", which is " + NameOf(part.state) + ". Release it first, or both together.");
        }
    }
    if (f.state != State::Obsolete) {
        // What is approved is the model with its parts as they are now.
        db.Run("UPDATE links SET target_version = (SELECT version FROM files WHERE id = target) WHERE version = ?", row);
    }
    db.Run("UPDATE versions SET released = 1 WHERE id = ?", row);
}

void Vault::Impl::NeedReleasedParts(const FileInfo& f, const std::set<Id>& together) const {
    if (f.state == State::Obsolete) {
        return; // It has the parts that it was released with.
    }
    for (const auto& use : graph.Uses(graph.At(f.id))) {
        const FileInfo part = File(use.part.file);
        const bool isTogether = together.contains(part.id);
        if (part.state == State::Obsolete && !isTogether) {
            throw VaultError(f.path + " uses " + part.path + ", which is Obsolete. Use another part, or release that one again.");
        }
        if (use.follow == Follow::Latest || (use.follow == Follow::Version && use.part.version == part.version)) {
            if (part.state != State::Released && !isTogether) {
                throw VaultError(f.path + " uses " + part.path + ", which is " + NameOf(part.state) + ". Release it first, or both together.");
            }
        } else if (use.follow == Follow::Version) {
            auto row = db.Query("SELECT released FROM versions WHERE file = ? AND number = ?", part.id, static_cast<Id>(use.part.version));
            if (!row.Next() || row.Int(0) == 0) {
                throw VaultError(f.path + " uses version " + std::to_string(use.part.version) + " of " + part.path +
                                 ", which was never released. Let it use a released version.");
            }
        }
    }
}

void Vault::Impl::FixParts(const User& by, const std::vector<Id>& files) {
    // First the versions of all, because they can use each other.
    for (const Id file : files) {
        const FileInfo f = File(file);
        const Id row = VersionRow(file, f.version);
        auto released = db.Query("SELECT released FROM versions WHERE id = ?", row);
        released.Next();
        const Id fresh = released.Int(0) != 0 ? RepeatVersion(by, file, row, "Released again as revision " + f.revision) : row;
        db.Run("UPDATE versions SET released = 1 WHERE id = ?", fresh);
    }
    for (const Id file : files) {
        const int version = File(file).version;
        const Id row = VersionRow(file, version);
        for (const auto& use : graph.Uses({file, version, false})) {
            db.Run("UPDATE links SET target_version = ? WHERE version = ? AND target = ?", static_cast<Id>(use.part.version), row, use.part.file);
        }
    }
    // A folder holds one version of each file, so an assembly with two of them would not open as it was approved.
    for (const Id file : files) {
        const auto clashes = graph.Clashes(graph.At(file));
        if (!clashes.empty()) {
            const auto& [part, first, second] = clashes.front();
            throw VaultError(File(file).path + " would have two versions of " + File(part).path + ": " + ShortName(File(first.second).path) + " uses version " +
                             std::to_string(first.first) + ", and " + ShortName(File(second.second).path) + " uses version " + std::to_string(second.first) +
                             ". Let both use the same one, with a new revision of the one that is released already.");
        }
    }
}

std::vector<FetchItem> Vault::FetchList(const std::vector<Id>& files, int version) const {
    if (version != 0 && files.size() != 1) {
        throw VaultError("Choose one file to get an old version.");
    }
    std::vector<FetchItem> list;
    std::set<Id> seen;
    std::vector<LinkGraph::Node> level;
    for (const Id file : files) {
        static_cast<void>(version != 0 ? impl_->File(file) : impl_->LiveFile(file));
        level.push_back(impl_->graph.At(file, version));
    }
    while (!level.empty()) {
        std::map<Id, LinkGraph::Node> next; // Of two versions at the same level, the newer one
        for (const auto& node : level) {
            if (!seen.insert(node.file).second) {
                continue;
            }
            const Id row = impl_->VersionRow(node.file, node.version);
            auto content = impl_->db.Query("SELECT content, size FROM versions WHERE id = ?", row);
            content.Next();
            list.push_back({node.file, impl_->File(node.file).path, node.version, content.Text(0), content.Number(1), impl_->OldLinks(node.file, row)});
            for (const auto& use : impl_->graph.Uses(node)) {
                const auto [known, isNew] = next.try_emplace(use.part.file, use.part);
                if (!isNew && known->second.version < use.part.version) {
                    known->second = use.part;
                }
            }
        }
        level.clear();
        for (const auto& [file, node] : next) {
            level.push_back(node);
        }
    }
    return list;
}

Design Vault::DesignOf(const std::vector<Id>& files) const {
    std::vector<Id> tops(files);
    std::set<Id> own;
    for (const auto& item : FetchList(files)) {
        own.insert(item.file);
    }
    for (const Id file : own) {
        for (const auto& user : impl_->UsedIn(file)) {
            const auto kind = KindOf(impl_->File(user.file));
            const bool isDrawing = kind == package::OwnFile::Drawing || kind == package::OwnFile::Presentation;
            if (isDrawing && !own.contains(user.file) && std::ranges::find(tops, user.file) == tops.end()) {
                tops.push_back(user.file);
            }
        }
    }
    Design design;
    for (auto& item : FetchList(tops)) {
        const FileInfo f = impl_->File(item.file);
        DesignFile file{std::move(item), TypeOf(f), {}};
        for (const auto& use : impl_->graph.Uses({file.file.file, file.file.version, false})) {
            file.uses.push_back(use.part.file);
        }
        design.push_back(std::move(file));
    }
    return design;
}

namespace {

StructureItem ItemOf(const FileInfo& f, int version) {
    const auto type = f.properties.find(kTypeProperty);
    return {f.id, f.path, version, f.version, f.state, f.revision, type == f.properties.end() ? std::string() : type->second, kNotCounted, {}};
}

} // namespace

Structure Vault::PartsList(Id file, int version) const {
    const auto walk = WalkDown(impl_->graph, impl_->graph.At(file, version));
    Structure list;
    list.links = walk.links;
    std::vector<bool> hasParts(walk.nodes.size(), false);
    for (const auto& link : walk.links) {
        hasParts[static_cast<std::size_t>(link.parent)] = true;
    }
    std::map<std::string, int> standard; // Places in the list
    for (std::size_t i = 0; i < walk.nodes.size(); ++i) {
        const auto& node = walk.nodes[i];
        FileInfo f = impl_->File(node.file);
        impl_->BeAtVersion(f, node);
        auto item = ItemOf(f, node.version);
        auto row = impl_->db.Query("SELECT v.id, v.revision, c.version IS NOT NULL FROM versions v LEFT JOIN counted_versions c ON c.version = v.id "
                                   "WHERE v.file = ? AND v.number = ?",
                                   node.file, static_cast<Id>(node.version));
        if (!row.Next()) {
            throw VaultError("The vault does not have version " + std::to_string(node.version) + " of this file.");
        }
        item.revision = row.Text(1);
        if (row.Int(2) == 0 && (hasParts[i] || item.type == kAssemblyType)) {
            list.notCounted.push_back(static_cast<int>(i));
        }
        auto properties = impl_->db.Query("SELECT name, value FROM properties WHERE version = ?", row.Number(0));
        while (properties.Next()) {
            item.properties.emplace(properties.Text(0), properties.Text(1));
        }
        list.items.push_back(std::move(item));
        auto parts = impl_->db.Query("SELECT key, quantity FROM standard_parts WHERE version = ?", row.Number(0));
        while (parts.Next()) {
            const auto [place, isNew] = standard.try_emplace(parts.Text(0), static_cast<int>(walk.nodes.size() + standard.size()));
            list.links.push_back({static_cast<int>(i), place->second, parts.Number(1)});
        }
    }
    list.items.resize(walk.nodes.size() + standard.size());
    for (const auto& [key, place] : standard) {
        list.items[static_cast<std::size_t>(place)].path = key;
    }
    const auto totals = Totals(list.items.size(), list.links);
    for (std::size_t i = 0; i < totals.size(); ++i) {
        list.items[i].total = totals[i];
    }
    return list;
}

Structure Vault::WhereUsed(Id file) const {
    const auto walk = WalkUp(impl_->graph, file);
    Structure list;
    list.links = walk.links;
    for (const auto& node : walk.nodes) {
        FileInfo f = impl_->File(node.file);
        impl_->BeAtVersion(f, node);
        list.items.push_back(ItemOf(f, node.version));
    }
    // How many of the file are in one of each, so the same sum from the file upwards.
    auto links = walk.links;
    for (auto& link : links) {
        std::swap(link.parent, link.part);
    }
    try {
        const auto totals = Totals(list.items.size(), links);
        for (std::size_t i = 0; i < totals.size(); ++i) {
            list.items[i].total = totals[i];
        }
    } catch (const VaultError&) {
        // An old vault can hold assemblies that contain each other. The list still helps to find them.
    }
    return list;
}

void Vault::StoreCounts(const User& by, const std::vector<PartCounts>& counts) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    for (const auto& count : counts) {
        const Id row = impl_->VersionRow(count.file, count.version);
        if (!impl_->db.Query("SELECT 1 FROM counted_versions WHERE version = ?", row).Next()) { // The first one stays.
            impl_->StoreCounts(row, count.parts, count.standard);
        }
    }
    all.Commit();
}

void Vault::SetFollow(const User& by, Id file, const std::vector<Id>& parts, Follow follow, int version) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    const FileInfo f = impl_->LiveFile(file);
    if (f.state != State::InWork) {
        throw VaultError(f.path + " is " + NameOf(f.state) + ", so the versions of its parts stay as they are.");
    }
    if (!f.checkedOutBy.empty() && f.checkedOutBy != by.name) {
        impl_->NotCheckedOut(f);
    }
    if (follow == Follow::Version && parts.size() != 1) {
        throw VaultError("Choose one part to set its version.");
    }
    const Id row = impl_->VersionRow(file, f.version);
    for (const Id part : parts) {
        const FileInfo p = impl_->File(part);
        if (!impl_->db.Query("SELECT 1 FROM links WHERE version = ? AND target = ?", row, part).Next()) {
            throw VaultError(f.path + " does not use " + p.path + ".");
        }
        std::string what = "newest version";
        if (follow == Follow::Released) {
            what = "newest released version";
            if (impl_->graph.ReleasedVersion(part) == 0) {
                throw VaultError(p.path + " has no released version yet.");
            }
        } else if (follow == Follow::Version) {
            what = "version " + std::to_string(version);
            static_cast<void>(impl_->VersionRow(part, version));
        }
        if (follow == Follow::Latest) {
            impl_->db.Run("DELETE FROM follows WHERE file = ? AND target = ?", file, part);
        } else {
            impl_->db.Run("INSERT OR REPLACE INTO follows (file, target, follow, version) VALUES (?, ?, ?, ?)", file, part, static_cast<Id>(follow),
                          static_cast<Id>(follow == Follow::Version ? version : 0));
        }
        impl_->Log(file, by, "Set the version of a part", p.name + ": " + what);
    }
    impl_->NeedNoLoop({file});
    all.Commit();
}

} // namespace spark3d::services::pdm
