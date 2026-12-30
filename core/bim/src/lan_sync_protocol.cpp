#include "spark3d/bim/lan_sync_protocol.hpp"

#include <nlohmann/json.hpp>

namespace spark3d::bim {

namespace {
using json = nlohmann::json;
} // namespace

std::string SyncEnvelope::ToJson() const {
    json j;
    j["clientId"] = clientId;
    j["sinceSeq"] = sinceSeq;
    j["serverSeq"] = serverSeq;
    WorksharingOpLog tmp;
    for (const auto& op : ops) {
        tmp.Append(op);
    }
    j["opsJsonl"] = tmp.ToJsonl();
    return j.dump();
}

Result<SyncEnvelope> SyncEnvelope::FromJson(const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        SyncEnvelope env;
        env.clientId = j.value("clientId", "");
        env.sinceSeq = j.value("sinceSeq", static_cast<std::uint64_t>(0));
        env.serverSeq = j.value("serverSeq", static_cast<std::uint64_t>(0));
        const std::string opsJsonl = j.value("opsJsonl", "");
        if (!opsJsonl.empty()) {
            const auto parsed = WorksharingOpLog::FromJsonl(opsJsonl);
            if (!parsed.ok) {
                return Result<SyncEnvelope>::Failure(parsed.error);
            }
            env.ops = parsed.value.Operations();
        }
        return Result<SyncEnvelope>::Success(std::move(env));
    } catch (const std::exception& ex) {
        return Result<SyncEnvelope>::Failure(std::string("Invalid sync envelope JSON: ") + ex.what());
    }
}

std::uint64_t LanSyncBroker::PushOps(const std::string& clientId, const std::vector<WorksharingOp>& ops) {
    for (auto op : ops) {
        op.seq = 0; // Server assigns canonical monotonic sequence
        if (op.author.empty()) {
            op.author = clientId;
        }
        log_.Append(std::move(op));
    }
    return log_.LastSequence();
}

SyncEnvelope LanSyncBroker::PullSince(const std::string& clientId, std::uint64_t sinceSeq) const {
    SyncEnvelope env;
    env.clientId = clientId;
    env.sinceSeq = sinceSeq;
    env.serverSeq = log_.LastSequence();
    for (const auto& op : log_.Operations()) {
        if (op.seq > sinceSeq) {
            env.ops.push_back(op);
        }
    }
    return env;
}

Result<bool> LanSyncBroker::LoadLog(const std::filesystem::path& path) {
    auto loaded = WorksharingOpLog::LoadJsonl(path);
    if (!loaded.ok) {
        return Result<bool>::Failure(loaded.error);
    }
    log_ = std::move(loaded.value);
    return Result<bool>::Success(true);
}

} // namespace spark3d::bim
