#include "document_session_impl.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "target_bodies.hpp"

#include <TDocStd_Application.hxx>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace spark3d::document {

namespace {

constexpr int kUndoLimit = 100;

/// Different for all contents of all documents in this program.
std::uint64_t NextContentId() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

} // namespace

DocumentSession::Impl::Impl() {
    app = new TDocStd_Application();
    app->NewDocument("MDTV-Standard", doc);
    doc->SetUndoLimit(kUndoLimit);
}

BodyRecord* DocumentSession::Impl::FindBody(std::string_view id) {
    for (auto& b : bodies) {
        if (b.id == id) {
            return &b;
        }
    }
    return nullptr;
}

const BodyRecord* DocumentSession::Impl::FindBody(std::string_view id) const {
    for (const auto& b : bodies) {
        if (b.id == id) {
            return &b;
        }
    }
    return nullptr;
}

FeatureNode* DocumentSession::Impl::FindFeature(std::string_view id) {
    for (auto& f : features) {
        if (f.id == id) {
            return &f;
        }
    }
    return nullptr;
}

const FeatureNode* DocumentSession::Impl::FindFeature(std::string_view id) const {
    for (const auto& f : features) {
        if (f.id == id) {
            return &f;
        }
    }
    return nullptr;
}

void DocumentSession::Impl::Restore(const DocumentSnapshot& snapshot) {
    static_cast<DocumentSnapshot&>(*this) = snapshot;
    steps.clear();
}

std::vector<std::string> DocumentSession::Impl::LostReferences(const DocumentSnapshot& before) const {
    std::vector<std::string> lost;
    const auto has = [](const std::vector<BodyRecord>& all,
                            const BoundaryGroupBinding& group,
                            const std::string& faceId) {
        return std::any_of(all.begin(), all.end(), [&](const BodyRecord& b) {
            return b.id == group.bodyId && ResolveFace(b, faceId).has_value();
        });
    };
    for (const auto& group : boundaryGroups) {
        for (const auto& faceId : group.faceIds) {
            if (has(before.bodies, group, faceId) && !has(bodies, group, faceId)) {
                lost.push_back(group.groupName + ": " + faceId);
            }
        }
    }
    return lost;
}

bool DocumentSession::Impl::ValidateAllBodies(std::string& errorOut) const {
    for (const auto& b : bodies) {
        if (b.valid && b.valid == b.shape.Impl()) {
            continue;
        }
        const auto report = kernel::KernelAdapter::Validate(b.shape);
        if (!report.isValid) {
            errorOut = "Validation failed for body '" + b.id + "': " + report.message;
            return false;
        }
    }
    return true;
}

DocumentSession::DocumentSession()
    : impl_(std::make_unique<Impl>()) {}

DocumentSession::~DocumentSession() = default;
DocumentSession::DocumentSession(DocumentSession&&) noexcept = default;
DocumentSession& DocumentSession::operator=(DocumentSession&&) noexcept = default;

CommandResult DocumentSession::ExecuteTransaction(
    std::string_view commandName,
    const std::function<CommandResult()>& action) {
    const std::string name(commandName);
    if (impl_->inTransaction) {
        return CommandResult::Failure(name, "Nested transactions are not allowed", false);
    }
    if (impl_->unedited) {
        return CommandResult::Failure(name, "Finish editing the feature first", false);
    }
    if (!impl_->onlyRecord.empty() && name != "SetRecord:" + impl_->onlyRecord) {
        return CommandResult::Failure(name, kModelIsElsewhere, false);
    }

    // Clears the flag however this function exits, so a failure can never lock the document.
    struct TransactionGuard {
        bool& active;
        explicit TransactionGuard(bool& flag) : active(flag) { active = true; }
        ~TransactionGuard() { active = false; }
        TransactionGuard(const TransactionGuard&) = delete;
        TransactionGuard& operator=(const TransactionGuard&) = delete;
    };
    const TransactionGuard guard(impl_->inTransaction);

    // 1. SNAPSHOT (document state + OCAF OpenCommand)
    DocumentSnapshot before = impl_->Capture();
    impl_->doc->OpenCommand();

    auto rollback = [&](const std::string& reason) -> CommandResult {
        impl_->Restore(before);
        impl_->doc->AbortCommand();
        return CommandResult::Failure(name, reason, true);
    };

    CommandResult res;
    try {
        // 2. EXECUTE
        res = action();
        if (!res.ok) {
            auto failure = rollback(res.error.empty() ? "Command returned failure" : res.error);
            failure.failedFeatureIds = std::move(res.failedFeatureIds);
            return failure;
        }

        if (auto ruled = impl_->EnforceRules(); !ruled.ok) {
            return rollback(ruled.error);
        } else {
            res.notes = std::move(ruled.notes);
            res.affectedBodyIds.insert(res.affectedBodyIds.end(), ruled.affectedBodyIds.begin(), ruled.affectedBodyIds.end());
        }
        impl_->KeepConfiguration();

        // 3. VALIDATE via BRepCheck_Analyzer::IsValid() on all bodies
        std::string validationError;
        if (!impl_->ValidateAllBodies(validationError)) {
            return rollback(validationError);
        }

        // 4. COMMIT, which makes the undo step in OCAF
        impl_->CountInOcaf();
        impl_->doc->CommitCommand();
    } catch (const std::exception& ex) {
        return rollback(std::string("Exception during command: ") + ex.what());
    } catch (...) {
        return rollback("Unknown exception during command");
    }

    // 5. Record the undo mirror
    impl_->contentId = NextContentId();
    res.lostReferences = impl_->LostReferences(before);
    impl_->undoStack.push_back(std::move(before));
    if (static_cast<int>(impl_->undoStack.size()) > kUndoLimit) {
        impl_->undoStack.erase(impl_->undoStack.begin());
    }
    impl_->redoStack.clear();

    res.commandName = name;
    res.rolledBack = false;
    return res;
}

std::string DocumentSession::Record(std::string_view name) const {
    const auto it = impl_->records.find(name);
    return it == impl_->records.end() ? std::string() : *it->second;
}

CommandResult DocumentSession::SetRecord(std::string_view name, std::string text) {
    return ExecuteTransaction("SetRecord:" + std::string(name), [&]() -> CommandResult {
        if (text.empty()) {
            impl_->records.erase(std::string(name));
        } else {
            impl_->records.insert_or_assign(std::string(name), std::make_shared<const std::string>(std::move(text)));
        }
        return CommandResult::Success("SetRecord");
    });
}

CommandResult DocumentSession::SetRecords(std::map<std::string, std::string> texts) {
    return ExecuteTransaction("SetRecords", [&]() -> CommandResult {
        for (auto& [name, text] : texts) {
            if (text.empty()) {
                impl_->records.erase(name);
            } else {
                impl_->records.insert_or_assign(name, std::make_shared<const std::string>(std::move(text)));
            }
        }
        return CommandResult::Success("SetRecords");
    });
}

void DocumentSession::AllowOnlyRecord(std::string_view name) {
    impl_->onlyRecord = std::string(name);
}

Animation DocumentSession::GetAnimation() const {
    return impl_->animation;
}

CommandResult DocumentSession::SetAnimation(Animation animation) {
    return ExecuteTransaction("SetAnimation", [&]() -> CommandResult {
        for (const auto& action : animation.actions) {
            if (auto error = CheckAction(action); !error.empty()) {
                return CommandResult::Failure("SetAnimation", std::move(error));
            }
        }
        impl_->animation = std::move(animation);
        return CommandResult::Success("SetAnimation");
    });
}

void DocumentSession::SetPartLoader(PartLoader loader) {
    impl_->loadPart = std::move(loader);
}

void DocumentSession::SetSketchSolver(SketchSolveFunction solver, SpaceSolveFunction spaceSolver) {
    impl_->solveSketch = std::move(solver);
    impl_->solveSpace = std::move(spaceSolver);
    impl_->checkpoints.Clear();
}

bool DocumentSession::CanUndo() const {
    return !impl_->unedited && !impl_->undoStack.empty() && impl_->doc->GetAvailableUndos() > 0;
}

bool DocumentSession::CanRedo() const {
    return !impl_->unedited && !impl_->redoStack.empty() && impl_->doc->GetAvailableRedos() > 0;
}

CommandResult DocumentSession::Undo() {
    if (!CanUndo()) {
        return CommandResult::Failure("Undo", "Nothing to undo", false);
    }
    const DocumentSnapshot current = impl_->Capture();
    if (!impl_->doc->Undo()) {
        return CommandResult::Failure("Undo", "OCAF Undo failed", false);
    }
    const DocumentSnapshot prev = std::move(impl_->undoStack.back());
    impl_->undoStack.pop_back();
    impl_->redoStack.push_back(current);
    impl_->Restore(prev);
    return CommandResult::Success("Undo");
}

CommandResult DocumentSession::Redo() {
    if (!CanRedo()) {
        return CommandResult::Failure("Redo", "Nothing to redo", false);
    }
    const DocumentSnapshot current = impl_->Capture();
    if (!impl_->doc->Redo()) {
        return CommandResult::Failure("Redo", "OCAF Redo failed", false);
    }
    const DocumentSnapshot next = std::move(impl_->redoStack.back());
    impl_->redoStack.pop_back();
    impl_->undoStack.push_back(current);
    impl_->Restore(next);
    return CommandResult::Success("Redo");
}

DocumentState DocumentSession::ExportState() const {
    const DocumentSnapshot& whole = impl_->unedited ? *impl_->unedited : *impl_;
    DocumentState state;
    state.features = whole.features;
    for (const auto& p : whole.globalParams.List()) {
        state.parameterExpressions[p.name] = p.expression;
    }
    state.boundaryGroups = whole.boundaryGroups;
    state.configurations = whole.configurations;
    state.rules = whole.rules;
    for (const auto& [name, text] : whole.records) {
        state.records.emplace(name, *text);
    }
    state.animation = whole.animation;
    state.nextFeatureNum = whole.nextFeatureNum;
    state.nextBodyNum = whole.nextBodyNum;
    // The size of a component is up to its own file, which may change.
    for (const auto& b : whole.bodies) {
        if (ComponentOfBody(whole.features, b.id).component) {
            continue;
        }
        if (b.stored && b.stored->of == b.shape.Impl()) {
            state.bodyVolumes[b.id] = b.stored->volume;
        } else if (const auto volume = kernel::KernelAdapter::ComputeVolume(b.shape)) {
            state.bodyVolumes[b.id] = volume.value;
        }
    }
    state.finished = BodiesToKeep(whole.features, whole.bodies);
    return state;
}

CommandResult DocumentSession::LoadState(const DocumentState& state) {
    const std::string name = "Open";
    if (impl_->inTransaction) {
        return CommandResult::Failure(name, "Cannot open a document during a command", false);
    }
    auto loaded = std::make_unique<Impl>();
    loaded->solveSketch = impl_->solveSketch;
    loaded->loadPart = impl_->loadPart;
    loaded->solveSpace = impl_->solveSpace;
    CommandResult result;
    try {
        // Expressions may refer to each other, so add them until no more can be added.
        auto waiting = state.parameterExpressions;
        std::string error;
        for (bool progress = true; progress && !waiting.empty();) {
            progress = std::erase_if(waiting, [&](const auto& entry) {
                return loaded->globalParams.SetExpression(entry.first, entry.second, &error);
            }) > 0;
        }
        if (!waiting.empty()) {
            return CommandResult::Failure(name, "Parameter '" + waiting.begin()->first + "': " + error, false);
        }
        loaded->features = state.features;
        std::unordered_set<std::string> ids;
        for (const auto& f : loaded->features) {
            if (!ids.insert(f.id).second) {
                return CommandResult::Failure(name, "Two features have the ID '" + f.id + "'", false);
            }
        }
        loaded->boundaryGroups = state.boundaryGroups;
        loaded->rules = state.rules;
        for (const auto& [key, content] : state.records) {
            loaded->records.emplace(key, std::make_shared<const std::string>(content));
        }
        for (const auto& action : state.animation.actions) {
            if (CheckAction(action).empty()) { // The model is worth more than a wrong animation.
                loaded->animation.actions.push_back(action);
            }
        }
        loaded->configurations = state.configurations;
        if (auto problem = CheckConfigurationNames(loaded->configurations); !problem.empty()) {
            return CommandResult::Failure(name, std::move(problem), false);
        }
        loaded->nextFeatureNum = state.nextFeatureNum;
        loaded->nextBodyNum = state.nextBodyNum;
        // A part file may be missing, or no longer have the face that a constraint needs. The assembly
        // opens all the same and marks what does not work.
        const bool isAssembly = std::any_of(loaded->features.begin(), loaded->features.end(),
                                            [](const auto& f) { return !f.componentFile.empty(); });
        if (isAssembly) {
            // A dimension that no longer fits to a changed file is no reason to keep the document closed.
            static_cast<void>(loaded->TakeAllSources());
        }
        if (state.finished && !state.finished->displayOnly && SameFeatures(state.finished->features, state.features)) {
            loaded->bodies = state.finished->bodies;
            result = CommandResult::Success(name);
            for (const auto& f : loaded->features) {
                if (IsActive(f)) {
                    result.affectedFeatureIds.push_back(f.id);
                }
            }
            for (const auto& b : loaded->bodies) {
                result.affectedBodyIds.push_back(b.id);
            }
        } else {
            result = loaded->RebuildAllBodies(isAssembly ? LaterFailures::Keep : LaterFailures::Refuse);
            if (std::any_of(loaded->features.begin(), loaded->features.end(), [](const auto& f) { return f.notLoaded; })) {
                static_cast<void>(loaded->SuppressDependents(result));
            }
        }
        std::string validationError;
        if (result.ok && !loaded->ValidateAllBodies(validationError)) {
            result = CommandResult::Failure(name, validationError, false);
        }
        if (!result.ok) {
            return CommandResult::Failure(name, result.error, false);
        }
        loaded->KeepConfiguration();
        loaded->doc->OpenCommand();
        loaded->CountInOcaf();
        loaded->doc->CommitCommand();
        loaded->doc->ClearUndos();
    } catch (const std::exception& ex) {
        return CommandResult::Failure(name, std::string("Cannot rebuild the document: ") + ex.what(), false);
    }
    loaded->contentId = NextContentId();
    impl_ = std::move(loaded);
    result.commandName = name;
    return result;
}

std::unique_ptr<ICommandSession> DocumentSession::Copy() const {
    auto copy = std::make_unique<DocumentSession>();
    copy->impl_->Restore(impl_->unedited ? *impl_->unedited : impl_->Capture());
    copy->impl_->solveSketch = impl_->solveSketch;
    copy->impl_->loadPart = impl_->loadPart;
    copy->impl_->solveSpace = impl_->solveSpace;
    copy->impl_->checkpoints = impl_->checkpoints;
    return copy;
}

CommandResult DocumentSession::Adopt(std::string_view commandName, const ICommandSession& changed) {
    const auto* other = dynamic_cast<const DocumentSession*>(&changed);
    if (!other || other == this || other->impl_->unedited) {
        return CommandResult::Failure(std::string(commandName), "These changes cannot be taken over", false);
    }
    return ExecuteTransaction(commandName, [&]() {
        impl_->Restore(other->impl_->Capture());
        std::vector<std::string> ids;
        for (const auto& body : impl_->bodies) {
            ids.push_back(body.id);
        }
        return CommandResult::Success(std::string(commandName), std::move(ids));
    });
}

void DocumentSession::Reset() {
    auto solver = std::move(impl_->solveSketch);
    auto spaceSolver = std::move(impl_->solveSpace);
    auto loader = std::move(impl_->loadPart);
    impl_ = std::make_unique<Impl>();
    impl_->loadPart = std::move(loader);
    impl_->solveSketch = std::move(solver);
    impl_->solveSpace = std::move(spaceSolver);
    impl_->contentId = NextContentId();
}

struct DocumentSession::SetAside final : SetAsideDocument {
    std::unique_ptr<Impl> impl;
};

std::unique_ptr<SetAsideDocument> DocumentSession::Exchange(std::unique_ptr<SetAsideDocument> next) {
    auto aside = std::make_unique<SetAside>();
    auto* wanted = dynamic_cast<SetAside*>(next.get());
    aside->impl = std::move(impl_);
    if (wanted && wanted->impl) {
        impl_ = std::move(wanted->impl);
    } else {
        impl_ = std::make_unique<Impl>();
        impl_->contentId = NextContentId();
    }
    impl_->loadPart = aside->impl->loadPart;
    impl_->solveSketch = aside->impl->solveSketch;
    impl_->solveSpace = aside->impl->solveSpace;
    return aside;
}

std::uint64_t DocumentSession::ContentId() const {
    return impl_->contentId;
}

} // namespace spark3d::document
