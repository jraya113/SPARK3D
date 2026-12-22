#pragma once

#include <filesystem>
#include <functional>
#include <string>

namespace spark3d::services::cloud {

struct RemoteWorkerHealth {
    bool ok = false;
    bool hasCalculix = false;
    bool hasOpenFoam = false;
    std::string error;
};

struct RemoteJobStatus {
    bool ok = false;
    std::string jobId;
    std::string solver;
    std::string status; // "running", "completed", "failed", "cancelled"
    int exitCode = -1;
    std::string error;
};

struct RemoteArtifactResult {
    bool ok = false;
    std::filesystem::path outputPath;
    std::string error;
};

/// C++ client for SPARK3D's Dockerized Linux FEA/CFD solver worker
/// (services/cloud/worker_server.py), allowing desktop and Android clients
/// to offload heavy CalculiX / OpenFOAM solves remotely.
class RemoteSolverClient {
public:
    using LogCallback = std::function<void(const std::string& chunk)>;

    /// `bearerToken` is for a worker behind a proxy that asks for one. It is only sent over
    /// https, or over http to this computer. A transfer that makes no progress for `timeoutMs`
    /// fails.
    explicit RemoteSolverClient(std::string baseUrl, std::string bearerToken = {}, int timeoutMs = 30000);

    [[nodiscard]] const std::string& BaseUrl() const noexcept { return baseUrl_; }

    /// GET /health
    [[nodiscard]] RemoteWorkerHealth CheckHealth() const;

    /// POST /jobs (multipart/form-data: solver, job_name, input_file)
    [[nodiscard]] RemoteJobStatus SubmitJob(
        const std::string& solver,
        const std::string& jobName,
        const std::filesystem::path& inputFile) const;

    /// GET /jobs/{job_id}
    [[nodiscard]] RemoteJobStatus GetJobStatus(const std::string& jobId) const;

    /// POST /jobs/{job_id}/cancel
    [[nodiscard]] RemoteJobStatus CancelJob(const std::string& jobId) const;

    /// GET /jobs/{job_id}/artifacts/{filename}
    [[nodiscard]] RemoteArtifactResult DownloadArtifact(
        const std::string& jobId,
        const std::string& filename,
        const std::filesystem::path& outputPath) const;

    /// Streams live solver output over WS /ws/jobs/{job_id}/logs (when Qt6::WebSockets
    /// is linked) or falls back cleanly to status polling.
    [[nodiscard]] RemoteJobStatus StreamLogs(
        const std::string& jobId,
        const LogCallback& onChunk,
        int pollIntervalMs = 250) const;

    // --- Pure protocol helpers (unit-tested offline) ---
    [[nodiscard]] static std::string BuildEndpointUrl(
        const std::string& baseUrl,
        const std::string& path);
    [[nodiscard]] static std::string BuildWebSocketLogUrl(
        const std::string& baseUrl,
        const std::string& jobId);
    [[nodiscard]] static RemoteWorkerHealth ParseHealthJson(const std::string& body);
    [[nodiscard]] static RemoteJobStatus ParseJobStatusJson(const std::string& body);

private:
    /// Returns why the token must not be sent to this address, or an empty string.
    [[nodiscard]] std::string CheckTransport() const;

    std::string baseUrl_;
    std::string bearerToken_;
    int timeoutMs_ = 30000;
};

} // namespace spark3d::services::cloud
