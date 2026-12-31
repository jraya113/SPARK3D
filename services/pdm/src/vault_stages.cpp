// States with names of their own.
#include "vault_impl.hpp"

#include <algorithm>
#include <set>

namespace spark3d::services::pdm {

void Vault::SetStage(const User& by, const std::vector<Id>& files, const std::string& name, const std::string& comment) {
    Need(by, Role::Editor);
    CheckComment(comment);
    if (name.empty()) {
        Transaction all(impl_->db);
        for (const Id file : std::set<Id>(files.begin(), files.end())) {
            const FileInfo f = impl_->LiveFile(file);
            impl_->NotInOrder(f);
            impl_->NotCheckedOut(f);
            if (!f.stage.empty()) {
                impl_->ForgetStage(file);
                impl_->Log(file, by, "Changed to " + NameOf(f.state), "Not " + f.stage + " any more" + (comment.empty() ? "" : ": " + comment));
            }
        }
        all.Commit();
        return;
    }
    const auto stages = Settings().stages;
    const auto stage = std::ranges::find_if(stages, [key = KeyOf(name)](const Stage& one) { return KeyOf(one.name) == key; });
    if (stage == stages.end()) {
        throw VaultError("This vault has no state with the name " + name + ".");
    }
    Need(by, stage->role);
    Transaction all(impl_->db);
    std::vector<Id> others; // Those that also change what may be done with them
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        const FileInfo f = impl_->LiveFile(file);
        impl_->NotInOrder(f);
        impl_->NotCheckedOut(f);
        if (f.state != stage->state) {
            others.push_back(file);
        }
    }
    if (!others.empty()) {
        SetState(by, others, stage->state, comment);
    }
    for (const Id file : std::set<Id>(files.begin(), files.end())) {
        const FileInfo f = impl_->File(file);
        if (f.stage != stage->name) {
            impl_->db.Run("INSERT OR REPLACE INTO file_stages (file, stage) VALUES (?, ?)", file, stage->name);
            impl_->Log(file, by, "Changed to " + stage->name, "Revision " + f.revision + (comment.empty() ? "" : ": " + comment));
        }
    }
    all.Commit();
}

} // namespace spark3d::services::pdm
