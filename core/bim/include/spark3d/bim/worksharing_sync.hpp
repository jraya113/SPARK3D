#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/worksets.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::bim {

// ---------------------------------------------------------------------------
// 1. Local LAN Operation Log (.sparklog.jsonl)
// ---------------------------------------------------------------------------

enum class WorksharingOpKind {
    AddElement,
    ModifyElement,
    DeleteElement,
    ClaimWorkset,
    ReleaseWorkset,
};

struct WorksharingOp {
    std::uint64_t seq = 0;
    std::string timestampIso;
    std::string author;
    std::string workset;
    WorksharingOpKind kind = WorksharingOpKind::ModifyElement;
    std::string elementId;
    std::string summary;
    std::optional<IfcElement> payload; // Present for AddElement / ModifyElement
};

/// Append-only JSONL operation log suitable for local LAN folders (SMB, Syncthing, local repo).
class WorksharingOpLog {
public:
    WorksharingOp& Append(WorksharingOp op);

    [[nodiscard]] const std::vector<WorksharingOp>& Operations() const noexcept { return ops_; }
    [[nodiscard]] std::size_t Size() const noexcept { return ops_.size(); }
    [[nodiscard]] std::uint64_t LastSequence() const noexcept { return nextSeq_ > 0 ? nextSeq_ - 1 : 0; }
    void Clear();

    [[nodiscard]] std::string ToJsonl() const;
    [[nodiscard]] static Result<WorksharingOpLog> FromJsonl(const std::string& jsonl);

    [[nodiscard]] Result<bool> SaveJsonl(const std::filesystem::path& path) const;
    [[nodiscard]] static Result<WorksharingOpLog> LoadJsonl(const std::filesystem::path& path);

    /// Replays all operations in order onto `doc` (and optional `worksets`), returning applied count.
    std::size_t ReplayOnto(
        IfcDocument& doc,
        BimWorksetManager* worksets = nullptr,
        std::uint64_t afterSequence = 0) const;

private:
    std::vector<WorksharingOp> ops_;
    std::uint64_t nextSeq_ = 1;
};

// ---------------------------------------------------------------------------
// 2. Three-Way Element Merge & Conflict Resolver
// ---------------------------------------------------------------------------

enum class ConflictResolution {
    KeepOurs,
    TakeTheirs,
    KeepBothRenameTheirs,
};

struct MergeConflict {
    std::string elementId;
    std::string elementName;
    std::string reason;
    std::optional<IfcElement> baseElement;
    std::optional<IfcElement> oursElement;
    std::optional<IfcElement> theirsElement;
};

struct MergeResult {
    IfcDocument mergedDocument;
    std::size_t addedFromOurs = 0;
    std::size_t addedFromTheirs = 0;
    std::size_t modifiedFromOurs = 0;
    std::size_t modifiedFromTheirs = 0;
    std::size_t deletedCount = 0;
    std::vector<MergeConflict> conflicts;

    [[nodiscard]] bool HasConflicts() const noexcept { return !conflicts.empty(); }
};

class WorksharingMerger {
public:
    /// Performs a deterministic three-way element merge comparing `ours` and `theirs` against `base`.
    /// Conflicts are queued in `MergeResult::conflicts` with our version kept provisionally until resolved.
    [[nodiscard]] static MergeResult ThreeWayMerge(
        const IfcDocument& base,
        const IfcDocument& ours,
        const IfcDocument& theirs,
        double geometryToleranceM = 1e-4);

    /// Resolves a single queued conflict in `result` and removes it from `result.conflicts`.
    static bool ResolveConflict(
        MergeResult& result,
        const std::string& elementId,
        ConflictResolution resolution);
};

} // namespace spark3d::bim
