#pragma once

#include "spark3d/bim/worksharing_sync.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace spark3d::bim {

struct SyncEnvelope {
    std::string clientId;
    std::uint64_t sinceSeq = 0;
    std::uint64_t serverSeq = 0;
    std::vector<WorksharingOp> ops;

    [[nodiscard]] std::string ToJson() const;
    [[nodiscard]] static Result<SyncEnvelope> FromJson(const std::string& jsonText);
};

/// Pure C++20 cursor-based LAN sync session server/broker (zero external networking deps).
/// Ready to plug directly into `QTcpServer`, WebSocket, or SMB folder transport.
class LanSyncBroker {
public:
    /// Appends pushed operations from a client, assigning monotonic server sequence numbers.
    std::uint64_t PushOps(const std::string& clientId, const std::vector<WorksharingOp>& ops);

    /// Returns all operations with sequence > `sinceSeq`.
    [[nodiscard]] SyncEnvelope PullSince(const std::string& clientId, std::uint64_t sinceSeq) const;

    [[nodiscard]] std::uint64_t HeadSequence() const noexcept { return log_.LastSequence(); }
    [[nodiscard]] const WorksharingOpLog& Log() const noexcept { return log_; }

    /// Persists the broker log to a shared `.sparklog.jsonl` file.
    [[nodiscard]] Result<bool> SaveLog(const std::filesystem::path& path) const { return log_.SaveJsonl(path); }
    [[nodiscard]] Result<bool> LoadLog(const std::filesystem::path& path);

private:
    WorksharingOpLog log_;
};

} // namespace spark3d::bim
