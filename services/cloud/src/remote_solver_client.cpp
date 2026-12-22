#include "spark3d/services/cloud/remote_solver_client.hpp"

#include <QByteArray>
#include <QEventLoop>
#include <QFile>
#include <QHttpMultiPart>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#ifdef SPARK3D_HAS_QT_WEBSOCKETS
#include <QWebSocket>
#endif

#include <nlohmann/json.hpp>

#include <fstream>
#include <thread>

namespace spark3d::services::cloud {

namespace {

using json = nlohmann::json;

QNetworkRequest MakeRequest(const QUrl& url, const std::string& bearerToken) {
    QNetworkRequest req(url);
    if (!bearerToken.empty()) {
        req.setRawHeader("Authorization",
                         QByteArray::fromStdString("Bearer " + bearerToken));
    }
    return req;
}

bool PerformSyncHttp(
    QNetworkReply* reply,
    std::string& outBody,
    std::string& outErr) {
    if (!reply) {
        outErr = "Null QNetworkReply";
        return false;
    }
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const bool ok = (reply->error() == QNetworkReply::NoError);
    const QByteArray bytes = reply->readAll();
    outBody.assign(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    if (!ok) {
        outErr = reply->errorString().toStdString();
    }
    reply->deleteLater();
    return ok;
}

} // namespace

RemoteSolverClient::RemoteSolverClient(std::string baseUrl, std::string bearerToken)
    : baseUrl_(std::move(baseUrl)),
      bearerToken_(std::move(bearerToken)) {
    while (!baseUrl_.empty() && baseUrl_.back() == '/') {
        baseUrl_.pop_back();
    }
}

std::string RemoteSolverClient::BuildEndpointUrl(
    const std::string& baseUrl,
    const std::string& path) {
    std::string b = baseUrl;
    while (!b.empty() && b.back() == '/') {
        b.pop_back();
    }
    if (!path.empty() && path.front() == '/') {
        return b + path;
    }
    return b + "/" + path;
}

std::string RemoteSolverClient::BuildWebSocketLogUrl(
    const std::string& baseUrl,
    const std::string& jobId) {
    std::string url = BuildEndpointUrl(baseUrl, "/ws/jobs/" + jobId + "/logs");
    if (url.rfind("https://", 0) == 0) {
        url.replace(0, 8, "wss://");
    } else if (url.rfind("http://", 0) == 0) {
        url.replace(0, 7, "ws://");
    }
    return url;
}

RemoteWorkerHealth RemoteSolverClient::ParseHealthJson(const std::string& body) {
    RemoteWorkerHealth h;
    const json parsed = json::parse(body, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        h.error = "Invalid health JSON response";
        return h;
    }
    h.ok = parsed.value("status", "") == "ok";
    h.hasCalculix = parsed.value("ccx", false);
    h.hasOpenFoam = parsed.value("simpleFoam", false);
    if (!h.ok) {
        h.error = "Worker reported unhealthy status";
    }
    return h;
}

RemoteJobStatus RemoteSolverClient::ParseJobStatusJson(const std::string& body) {
    RemoteJobStatus st;
    const json parsed = json::parse(body, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        st.error = "Invalid job status JSON response";
        return st;
    }
    st.jobId = parsed.value("job_id", parsed.value("id", ""));
    st.solver = parsed.value("solver", "");
    st.status = parsed.value("status", "");
    if (parsed.contains("exit_code") && parsed["exit_code"].is_number_integer()) {
        st.exitCode = parsed["exit_code"].get<int>();
    }
    st.ok = !st.status.empty();
    if (!st.ok) {
        st.error = parsed.value("detail", "Missing job status");
    }
    return st;
}

RemoteWorkerHealth RemoteSolverClient::CheckHealth() const {
    QNetworkAccessManager mgr;
    const QUrl url(QString::fromStdString(BuildEndpointUrl(baseUrl_, "/health")));
    std::string body;
    std::string err;
    if (!PerformSyncHttp(mgr.get(MakeRequest(url, bearerToken_)), body, err)) {
        return {false, false, false, err};
    }
    return ParseHealthJson(body);
}

RemoteJobStatus RemoteSolverClient::SubmitJob(
    const std::string& solver,
    const std::string& jobName,
    const std::filesystem::path& inputFile) const {
    if (!std::filesystem::exists(inputFile)) {
        return {false, "", solver, "", -1, "Input file not found: " + inputFile.string()};
    }

    auto* multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    QHttpPart solverPart;
    solverPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                         QVariant("form-data; name=\"solver\""));
    solverPart.setBody(QByteArray::fromStdString(solver));
    multiPart->append(solverPart);

    QHttpPart namePart;
    namePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant("form-data; name=\"job_name\""));
    namePart.setBody(QByteArray::fromStdString(jobName));
    multiPart->append(namePart);

    auto* file = new QFile(QString::fromStdString(inputFile.string()));
    if (!file->open(QIODevice::ReadOnly)) {
        delete file;
        delete multiPart;
        return {false, "", solver, "", -1, "Failed to open input file: " + inputFile.string()};
    }
    file->setParent(multiPart);

    QHttpPart filePart;
    const std::string fname = inputFile.filename().string();
    filePart.setHeader(
        QNetworkRequest::ContentDispositionHeader,
        QVariant(QString::fromStdString(
            "form-data; name=\"input_file\"; filename=\"" + fname + "\"")));
    filePart.setBodyDevice(file);
    multiPart->append(filePart);

    QNetworkAccessManager mgr;
    const QUrl url(QString::fromStdString(BuildEndpointUrl(baseUrl_, "/jobs")));
    QNetworkReply* reply = mgr.post(MakeRequest(url, bearerToken_), multiPart);
    multiPart->setParent(reply);

    std::string body;
    std::string err;
    if (!PerformSyncHttp(reply, body, err)) {
        return {false, "", solver, "", -1, err};
    }
    RemoteJobStatus st = ParseJobStatusJson(body);
    if (st.solver.empty()) {
        st.solver = solver;
    }
    return st;
}

RemoteJobStatus RemoteSolverClient::GetJobStatus(const std::string& jobId) const {
    QNetworkAccessManager mgr;
    const QUrl url(QString::fromStdString(BuildEndpointUrl(baseUrl_, "/jobs/" + jobId)));
    std::string body;
    std::string err;
    if (!PerformSyncHttp(mgr.get(MakeRequest(url, bearerToken_)), body, err)) {
        return {false, jobId, "", "", -1, err};
    }
    return ParseJobStatusJson(body);
}

RemoteJobStatus RemoteSolverClient::CancelJob(const std::string& jobId) const {
    QNetworkAccessManager mgr;
    const QUrl url(QString::fromStdString(BuildEndpointUrl(baseUrl_, "/jobs/" + jobId + "/cancel")));
    std::string body;
    std::string err;
    if (!PerformSyncHttp(mgr.post(MakeRequest(url, bearerToken_), QByteArray{}), body, err)) {
        return {false, jobId, "", "", -1, err};
    }
    return ParseJobStatusJson(body);
}

RemoteArtifactResult RemoteSolverClient::DownloadArtifact(
    const std::string& jobId,
    const std::string& filename,
    const std::filesystem::path& outputPath) const {
    QNetworkAccessManager mgr;
    const QUrl url(QString::fromStdString(
        BuildEndpointUrl(baseUrl_, "/jobs/" + jobId + "/artifacts/" + filename)));
    std::string body;
    std::string err;
    if (!PerformSyncHttp(mgr.get(MakeRequest(url, bearerToken_)), body, err)) {
        return {false, {}, err};
    }
    if (!outputPath.parent_path().empty()) {
        std::filesystem::create_directories(outputPath.parent_path());
    }
    std::ofstream ofs(outputPath, std::ios::binary);
    if (!ofs) {
        return {false, {}, "Unable to write artifact: " + outputPath.string()};
    }
    ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
    return {static_cast<bool>(ofs), outputPath, ofs ? "" : "Write error"};
}

RemoteJobStatus RemoteSolverClient::StreamLogs(
    const std::string& jobId,
    const LogCallback& onChunk,
    [[maybe_unused]] int pollIntervalMs) const {
#ifdef SPARK3D_HAS_QT_WEBSOCKETS
    QWebSocket ws;
    QEventLoop loop;
    QObject::connect(&ws, &QWebSocket::textMessageReceived, [&](const QString& msg) {
        if (onChunk) {
            onChunk(msg.toStdString());
        }
    });
    QObject::connect(&ws, &QWebSocket::disconnected, &loop, &QEventLoop::quit);
    QObject::connect(&ws, &QWebSocket::errorOccurred, [&](QAbstractSocket::SocketError) {
        loop.quit();
    });
    const QUrl wsUrl(QString::fromStdString(BuildWebSocketLogUrl(baseUrl_, jobId)));
    ws.open(MakeRequest(wsUrl, bearerToken_));
    loop.exec();
    return GetJobStatus(jobId);
#else
    (void)onChunk;
    while (true) {
        const RemoteJobStatus st = GetJobStatus(jobId);
        if (!st.ok || st.status != "running") {
            return st;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(50, pollIntervalMs)));
    }
#endif
}

} // namespace spark3d::services::cloud
