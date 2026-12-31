// Change orders: files that are reviewed, approved and released together.
#include "vault_impl.hpp"

#include <QCryptographicHash>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kOrderColumns = "SELECT o.id, o.title, o.reason, o.state, o.author, o.created, o.changed, "
                                      "(SELECT COUNT(*) FROM order_files f WHERE f.change_order = o.id) FROM change_orders o ";

ChangeOrder ReadOrder(const Statement& row) {
    return {row.Number(0), row.Text(1), row.Text(2), static_cast<OrderState>(row.Int(3)), row.Text(4), row.Number(5), row.Number(6), row.Int(7)};
}

std::string NumberOf(const ChangeOrder& order) { return "Change order " + std::to_string(order.id); }

void CheckTitle(const std::string& title) {
    if (title.empty() || title.size() > 200) {
        throw VaultError(title.empty() ? "Enter a title for the change order." : "The title is too long.");
    }
}

std::string VersionText(int version, const std::string& revision) {
    return version == 0 ? "nothing" : "version " + std::to_string(version) + " (revision " + revision + ")";
}

} // namespace

ChangeOrder Vault::Impl::Order(Id order) const {
    auto row = db.Query(std::string(kOrderColumns) + "WHERE o.id = ?", order);
    if (!row.Next()) {
        throw VaultError("This change order does not exist.");
    }
    return ReadOrder(row);
}

ChangeOrder Vault::Impl::Draft(Id order) const {
    auto found = Order(order);
    if (found.state != OrderState::Draft) {
        throw VaultError(NumberOf(found) + " is " + NameOf(found.state) + ". Only a draft can be changed.");
    }
    return found;
}

void Vault::Impl::Touch(Id order) {
    db.Run("UPDATE change_orders SET changed = ? WHERE id = ?", Clock(), order);
}

void Vault::Impl::NotInOrder(const FileInfo& f) const {
    if (rules < 4) {
        return;
    }
    auto row = db.Query("SELECT o.id, o.title FROM order_files i JOIN change_orders o ON o.id = i.change_order WHERE i.file = ? AND o.state < ?", f.id,
                        static_cast<Id>(OrderState::Released));
    if (row.Next()) {
        throw VaultError(f.path + " is in change order " + row.Text(0) + ", " + row.Text(1) + ". Release that one, or take the file out of it.");
    }
}

std::vector<OrderFile> Vault::Impl::OrderFiles(const ChangeOrder& order) const {
    std::vector<OrderFile> files;
    auto rows = db.Query("SELECT file, action, version, revision, before_version, before_revision FROM order_files WHERE change_order = ?", order.id);
    const bool isDone = order.state == OrderState::Released || order.state == OrderState::Obsolete;
    while (rows.Next()) {
        const FileInfo f = File(rows.Number(0));
        OrderFile item{f.id, f.path, static_cast<OrderAction>(rows.Int(1)), f.state, f.version, f.revision, 0, {}};
        if (isDone) { // What it did stays, whatever comes later.
            item.version = rows.Int(2);
            item.revision = rows.Text(3);
            item.before = rows.Int(4);
            item.beforeRevision = rows.Text(5);
        } else if (item.before = graph.ReleasedVersion(f.id); item.before != 0) {
            auto version = db.Query("SELECT revision FROM versions WHERE file = ? AND number = ?", f.id, static_cast<Id>(item.before));
            item.beforeRevision = version.Next() ? version.Text(0) : std::string();
        }
        files.push_back(std::move(item));
    }
    std::ranges::sort(files, {}, &OrderFile::path);
    return files;
}

void Vault::Impl::AddImpact(const OrderFile& item, const std::set<Id>& together, std::map<std::pair<Id, int>, OrderImpact>& found) const {
    const auto walk = WalkUp(graph, item.file);
    std::vector<int> distance(walk.nodes.size(), 0);
    std::vector<bool> isUsed(walk.nodes.size(), false);
    std::vector<int> open{0};
    for (std::size_t next = 0; next < open.size(); ++next) { // Level by level
        for (const auto& link : walk.links) {
            if (link.part == open[next]) {
                isUsed[static_cast<std::size_t>(link.part)] = true;
                auto& far = distance[static_cast<std::size_t>(link.parent)];
                if (far == 0) {
                    far = distance[static_cast<std::size_t>(link.part)] + 1;
                    open.push_back(link.parent);
                }
            }
        }
    }
    std::set<Id> below;
    for (const auto& node : walk.nodes) {
        below.insert(node.file);
    }
    for (std::size_t i = 1; i < walk.nodes.size(); ++i) {
        const auto& node = walk.nodes[i];
        const FileInfo f = File(node.file);
        const auto uses = graph.Uses(node);
        const bool holdsOld = node.isFixed || !graph.IsCurrent(node) || std::ranges::any_of(uses, [&](const LinkGraph::Use& use) {
            return use.follow == Follow::Version && below.contains(use.part.file);
        });
        OrderImpact impact{f.id, f.path, node.version, f.state, f.revision, item.path, distance[i], !isUsed[i], Effect::Follows};
        if (together.contains(f.id)) {
            impact.effect = Effect::Included;
        } else if (item.action == OrderAction::MakeObsolete && distance[i] == 1 && !node.isFixed && graph.IsCurrent(node)) {
            impact.effect = Effect::Blocks;
        } else if (holdsOld) {
            impact.effect = Effect::Open;
        }
        const auto [known, isNew] = found.try_emplace({f.id, node.version}, impact);
        if (!isNew) {
            const auto effect = std::max(known->second.effect, impact.effect); // The one that needs more care
            if (impact.distance < known->second.distance) {
                known->second = impact;
            }
            known->second.effect = effect;
        }
    }
}

std::vector<OrderImpact> Vault::Impl::Impact(const ChangeOrder& order, const std::vector<OrderFile>& files) const {
    std::vector<OrderImpact> list;
    if (order.state == OrderState::Released || order.state == OrderState::Obsolete) {
        auto rows = db.Query("SELECT file, version, state, revision, part, distance, top, effect FROM order_impact WHERE change_order = ?", order.id);
        while (rows.Next()) {
            const FileInfo f = File(rows.Number(0));
            list.push_back({f.id, f.path, rows.Int(1), static_cast<State>(rows.Int(2)), rows.Text(3), rows.Text(4), rows.Int(5), rows.Int(6) != 0,
                            static_cast<Effect>(rows.Int(7))});
        }
    } else {
        std::set<Id> together;
        for (const auto& item : files) {
            together.insert(item.file);
        }
        std::map<std::pair<Id, int>, OrderImpact> found;
        for (const auto& item : files) {
            AddImpact(item, together, found);
        }
        for (auto& [key, impact] : found) {
            if (impact.effect == Effect::Open &&
                db.Query("SELECT 1 FROM order_decisions WHERE change_order = ? AND file = ? AND version = ?", order.id, key.first, static_cast<Id>(key.second)).Next()) {
                impact.effect = Effect::Keeps;
            }
            list.push_back(std::move(impact));
        }
    }
    std::ranges::sort(list, {}, [](const OrderImpact& impact) { return std::tie(impact.distance, impact.path, impact.version); });
    return list;
}

std::string Vault::Impl::Proposal(const std::vector<OrderFile>& files, const std::vector<OrderImpact>& impact) const {
    std::vector<std::string> lines;
    for (const auto& item : files) {
        lines.push_back(nlohmann::json::array({"file", item.file, static_cast<int>(item.action), item.version, item.before}).dump());
    }
    for (const auto& line : impact) {
        // An assembly that follows by itself may get new versions meanwhile. One that holds an old version is meant exactly.
        const bool isExact = line.effect == Effect::Open || line.effect == Effect::Keeps;
        lines.push_back(nlohmann::json::array({"use", line.file, isExact ? line.version : 0, static_cast<int>(isExact ? Effect::Open : line.effect)}).dump());
    }
    std::ranges::sort(lines);
    QCryptographicHash sum(QCryptographicHash::Sha256);
    for (const auto& line : lines) {
        sum.addData(QByteArray::fromStdString(line + "\n"));
    }
    return sum.result().toHex().toStdString();
}

void Vault::Impl::NeedDecisions(const ChangeOrder& order, const std::vector<OrderImpact>& impact) const {
    for (const auto& line : impact) {
        if (line.effect == Effect::Blocks) {
            throw VaultError(line.path + " still uses " + line.part + ", which becomes obsolete. Let it use another part first.");
        }
        if (line.effect == Effect::Open) {
            throw VaultError(line.path + ", version " + std::to_string(line.version) + ", holds an old version of " + line.part +
                             ". Decide in " + NumberOf(order) + " that it keeps it, or add the assembly to the order.");
        }
    }
}

void Vault::Impl::ReleaseOrder(const User& by, const ChangeOrder& order, const std::vector<OrderFile>& files, const std::vector<OrderImpact>& impact,
                               const std::string& reason) {
    std::vector<Id> obsolete;
    std::vector<Id> released;
    for (const auto& item : files) {
        (item.action == OrderAction::Release ? released : obsolete).push_back(item.file);
    }
    const std::string text = NumberOf(order) + (reason.empty() ? "" : ": " + reason);
    SetStates(by, obsolete, State::Obsolete, text);
    SetStates(by, released, State::Released, text);
    for (const auto& item : files) {
        const FileInfo f = File(item.file);
        db.Run("UPDATE order_files SET version = ?, revision = ?, before_version = ?, before_revision = ? WHERE change_order = ? AND file = ?",
               static_cast<Id>(f.version), f.revision, static_cast<Id>(item.before), item.beforeRevision, order.id, item.file);
    }
    for (const auto& line : impact) {
        db.Run("INSERT INTO order_impact (change_order, file, version, state, revision, part, distance, top, effect) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
               order.id, line.file, static_cast<Id>(line.version), static_cast<Id>(line.state), line.revision, line.part, static_cast<Id>(line.distance),
               static_cast<Id>(line.isTop), static_cast<Id>(line.effect));
    }
}

std::string Vault::Impl::LinesOf(const std::vector<OrderFile>& files) const {
    std::string text;
    for (const auto& item : files) {
        const std::string before = VersionText(item.before, item.beforeRevision);
        const FileInfo f = File(item.file);
        text += (text.empty() ? "" : "\n") + item.path + ": " +
                (item.action == OrderAction::MakeObsolete ? before + " becomes obsolete" : before + " to " + VersionText(f.version, f.revision));
    }
    return text;
}

// --- What users do with them --------------------------------------------------------------------

std::vector<ChangeOrder> Vault::Orders() const {
    std::vector<ChangeOrder> orders;
    for (auto rows = impl_->db.Query(std::string(kOrderColumns) + "ORDER BY o.id DESC"); rows.Next();) {
        orders.push_back(ReadOrder(rows));
    }
    return orders;
}

OrderDetails Vault::Order(Id order) const {
    OrderDetails details;
    details.order = impl_->Order(order);
    details.files = impl_->OrderFiles(details.order);
    details.impact = impl_->Impact(details.order, details.files);
    details.record = impl_->RecordOf(order);
    details.isIntact = impl_->IsRecordIntact();
    return details;
}

Id Vault::AddOrder(const User& by, const std::string& title, const std::string& reason) {
    Need(by, Role::Editor);
    CheckTitle(title);
    CheckComment(reason);
    Transaction all(impl_->db);
    impl_->db.Run("INSERT INTO change_orders (title, reason, state, author, created, changed, proposal) VALUES (?, ?, 0, ?, ?, ?, '')", title, reason, by.name,
                  impl_->Clock(), impl_->Clock());
    const Id order = impl_->db.LastId();
    impl_->Log(0, by, "Started change order " + std::to_string(order), title);
    impl_->Audit(by, "Started", reason, {}, order);
    all.Commit();
    return order;
}

void Vault::RewriteOrder(const User& by, Id order, const std::string& title, const std::string& reason) {
    Need(by, Role::Editor);
    CheckTitle(title);
    CheckComment(reason);
    Transaction all(impl_->db);
    static_cast<void>(impl_->Draft(order));
    impl_->db.Run("UPDATE change_orders SET title = ?, reason = ? WHERE id = ?", title, reason, order);
    impl_->Touch(order);
    impl_->Log(0, by, "Changed change order " + std::to_string(order), title);
    impl_->Audit(by, "Changed the text", reason, {}, order);
    all.Commit();
}

void Vault::AddToOrder(const User& by, Id order, const std::vector<Id>& files, OrderAction action) {
    Need(by, Role::Editor);
    if (files.empty()) {
        throw VaultError("Choose the files first.");
    }
    Transaction all(impl_->db);
    const auto draft = impl_->Draft(order);
    std::string names;
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        const FileInfo f = impl_->LiveFile(file);
        impl_->NotInOrder(f);
        if (impl_->BranchOf(file)) {
            throw VaultError(f.path + " is in a branch. Take the branch over first, and add the main file.");
        }
        const bool fits = f.state == (action == OrderAction::Release ? State::InWork : State::Released);
        if (!fits) {
            throw VaultError(f.path + " is " + NameOf(f.state) + ". " +
                             (action == OrderAction::Release ? "Start a new revision of it first, or send it back to work." : "Only a released file becomes obsolete."));
        }
        impl_->db.Run("INSERT INTO order_files (change_order, file, action) VALUES (?, ?, ?)", order, file, static_cast<Id>(action));
        impl_->Log(file, by, "Added to change order " + std::to_string(order), draft.title);
        names += (names.empty() ? "" : "\n") + f.path;
    }
    impl_->Touch(order);
    impl_->Audit(by, action == OrderAction::Release ? "Added files to release" : "Added files to make obsolete", {}, names, order);
    all.Commit();
}

void Vault::TakeFromOrder(const User& by, Id order, const std::vector<Id>& files) {
    Need(by, Role::Editor);
    if (files.empty()) {
        throw VaultError("Choose the files first.");
    }
    Transaction all(impl_->db);
    const auto draft = impl_->Draft(order);
    std::string names;
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        impl_->db.Run("DELETE FROM order_files WHERE change_order = ? AND file = ?", order, file);
        impl_->Log(file, by, "Taken out of change order " + std::to_string(order), draft.title);
        names += (names.empty() ? "" : "\n") + impl_->File(file).path;
    }
    impl_->Touch(order);
    impl_->Audit(by, "Took files out", {}, names, order);
    all.Commit();
}

void Vault::KeepOldVersion(const User& by, Id order, const std::vector<Id>& assemblies, const std::string& reason) {
    Need(by, Role::Editor);
    CheckComment(reason);
    Transaction all(impl_->db);
    const auto found = impl_->Order(order);
    if (found.state != OrderState::Draft && found.state != OrderState::InReview) {
        throw VaultError(NumberOf(found) + " is " + NameOf(found.state) + ", so nothing about it can be decided now.");
    }
    const std::set<Id> wanted(assemblies.begin(), assemblies.end());
    std::string names;
    for (const auto& line : impl_->Impact(found, impl_->OrderFiles(found))) {
        if (line.effect == Effect::Open && wanted.contains(line.file)) {
            impl_->db.Run("INSERT OR IGNORE INTO order_decisions (change_order, file, version) VALUES (?, ?, ?)", order, line.file, static_cast<Id>(line.version));
            names += (names.empty() ? "" : "\n") + line.path + ": version " + std::to_string(line.version);
        }
    }
    if (names.empty()) {
        throw VaultError("None of these assemblies needs a decision.");
    }
    impl_->Touch(order);
    impl_->Log(0, by, "Decided in change order " + std::to_string(order), "Keep the old version");
    impl_->Audit(by, "Keep the old version", reason, names, order);
    all.Commit();
}

bool Vault::MayMove(OrderState from, OrderState to, Role role) {
    using S = OrderState;
    static const std::map<std::pair<S, S>, Role> kMoves{
        {{S::Draft, S::InReview}, Role::Editor},    {{S::Draft, S::Cancelled}, Role::Editor},   {{S::InReview, S::Draft}, Role::Editor},
        {{S::InReview, S::Approved}, Role::Approver}, {{S::Approved, S::Draft}, Role::Approver}, {{S::Approved, S::Released}, Role::Approver},
        {{S::Released, S::Obsolete}, Role::Approver}};
    const auto move = kMoves.find({from, to});
    return move != kMoves.end() && role >= move->second;
}

void Vault::MoveOrder(const User& by, Id order, OrderState to, const std::string& reason) {
    CheckComment(reason);
    Transaction all(impl_->db);
    const auto now = impl_->Order(order);
    if (!MayMove(now.state, to, by.role)) {
        throw VaultError(MayMove(now.state, to, Role::Administrator)
                             ? "This needs the role " + NameOf(Role::Approver) + ", and you have the role " + NameOf(by.role) + "."
                             : NumberOf(now) + " is " + NameOf(now.state) + " and cannot become " + NameOf(to) + ".");
    }
    const auto files = impl_->OrderFiles(now);
    std::vector<Id> reviewed;
    for (const auto& item : files) {
        if (item.action == OrderAction::Release) {
            reviewed.push_back(item.file);
        }
    }
    if (to == OrderState::InReview) {
        if (files.empty()) {
            throw VaultError("Add files to the change order first.");
        }
        impl_->SetStates(by, reviewed, State::InReview, NumberOf(now));
        const auto impact = impl_->Impact(now, files);
        impl_->db.Run("UPDATE change_orders SET proposal = ? WHERE id = ?", impl_->Proposal(files, impact), order);
    } else if (to == OrderState::Draft) {
        impl_->SetStates(by, reviewed, State::InWork, NumberOf(now));
    } else if (to == OrderState::Approved || to == OrderState::Released) {
        const auto impact = impl_->Impact(now, files);
        auto proposal = impl_->db.Query("SELECT proposal FROM change_orders WHERE id = ?", order);
        if (!proposal.Next() || proposal.Text(0) != impl_->Proposal(files, impact)) {
            throw VaultError("What " + NumberOf(now) + " affects has changed since it was sent to review. Send it back to draft and to review again.");
        }
        impl_->NeedDecisions(now, impact);
        if (const auto problem = to == OrderState::Approved ? impl_->MayNotApprove(by, now) : std::string(); !problem.empty()) {
            throw VaultError(problem);
        }
        impl_->NeedNotesDone(reviewed);
        if (to == OrderState::Released) {
            impl_->ReleaseOrder(by, now, files, impact, reason);
        }
    }
    impl_->db.Run("UPDATE change_orders SET state = ? WHERE id = ?", static_cast<Id>(to), order);
    impl_->Touch(order);
    impl_->Log(0, by, NumberOf(now) + " changed to " + NameOf(to), reason);
    impl_->Audit(by, "Changed to " + NameOf(to), reason, impl_->LinesOf(files), order);
    all.Commit();
}

} // namespace spark3d::services::pdm
