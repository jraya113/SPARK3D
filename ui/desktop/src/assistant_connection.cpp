#include "assistant_connection.hpp"

#include "spark3d/services/scripting/script_runner.hpp"
#ifdef SPARK3D_HAS_MCP_BRIDGE
#include "spark3d/services/mcp/bridge.hpp"
#endif

#ifdef SPARK3D_HAS_RECOGNITION
#include "spark3d/recognition/feature_recognition.hpp"
#include "spark3d/recognition/scan_features.hpp"
#endif

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOpenGLContext>
#include <QStringList>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <mutex>
#include <thread>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using services::mcp::ToolAnswer;
using viewport::StandardView;

constexpr uint kStackSize = 16U * 1024U * 1024U; // Open CASCADE needs more than a thread gets on Windows
constexpr auto kLongestScript = std::chrono::seconds(120);
constexpr auto kStopCheck = std::chrono::milliseconds(50);
constexpr qsizetype kMostOutput = 20000; // An assistant pays for every character that it reads.

constexpr std::array kViews{
    std::pair{"isometric", StandardView::Isometric}, std::pair{"front", StandardView::Front}, std::pair{"back", StandardView::Back},
    std::pair{"left", StandardView::Left}, std::pair{"right", StandardView::Right}, std::pair{"top", StandardView::Top}, std::pair{"bottom", StandardView::Bottom}};

const char* const kPictureSchema = R"({"type": "object", "required": [], "properties": {
  "view": {"type": "string", "enum": ["isometric", "front", "back", "left", "right", "top", "bottom"], "description": "Where to look from. isometric when left out"},
  "bodies": {"type": "array", "items": {"type": "string"}, "description": "IDs of the bodies to show. All when left out"},
  "highlight": {"type": "array", "items": {"type": "string"}, "description": "IDs of bodies, faces or edges to color"},
  "cut": {"type": "string", "enum": ["XY", "XZ", "YZ"], "description": "Plane to cut the picture open at. The side towards the viewer is left out"},
  "offset": {"type": "number", "description": "Distance of the cut from the origin, along Z, Y or X"}}})";

const char* const kScriptSchema = R"({"type": "object", "required": ["script"], "properties": {
  "script": {"type": "string", "description": "JavaScript"}}})";

const char* const kJobSchema = R"({"type": "object", "required": ["name"], "properties": {
  "name": {"type": "string", "description": "What the job does, in a few words"}}})";

#ifdef SPARK3D_HAS_RECOGNITION
const char* const kBodySchema = R"({"type": "object", "required": [], "properties": {
  "body": {"type": "string", "description": "ID of the imported body. Not needed when there is only one body"}}})";
#endif

QJsonObject Parse(const std::string& arguments) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).object();
}

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

} // namespace

AssistantConnection::AssistantConnection(document::ICommandSession& session, std::function<QString()> busy, QObject* parent)
    : QObject(parent), session_(session), job_(session), busy_(std::move(busy)) {}

AssistantConnection::~AssistantConnection() {
    End();
}

void AssistantConnection::MakeServer() {
    End();
    stop_ = false;
    paused_ = false;
    server_ = std::make_unique<services::mcp::McpServer>(session_, [this]() { TellChange(); });
    server_->SetDocumentThread([this](const std::function<void()>& action) { return OnDocumentThread(action); });
    server_->SetChangeGate([this]() {
        if (readOnly_) {
            return tr("The person allows looking at the document only. They can change that in the AI Assistant window of Spark Designer.").toStdString();
        }
        const QString reason = paused_ || IsCallStopped() ? PausedReason() : busy_();
        if (reason.isEmpty()) {
            job_.NoteOthers();
        }
        return reason.toStdString();
    });
    server_->SetClientLog([this](const std::string& name) { emit ProgramNamed(QString::fromStdString(name)); });
    server_->SetCallStart([this](const std::string& tool) {
        pausesAtCall_ = pauses_.load();
        emit ToolStarted(QString::fromStdString(tool));
    });
    server_->SetCallLog([this](const std::string& tool, bool ok, const std::string& error) {
        emit ToolUsed(QString::fromStdString(tool), ok ? QString() : QString::fromStdString(error));
    });
    AddTools(*server_);
    if (moreTools_) {
        const Host host{[this](const std::function<void()>& action) { return OnDocumentThread(action); }, [this]() { return IsCallStopped(); },
                        [this](const QString& script, const services::scripting::ScriptOptions& options, const std::string& name) {
                            return RunScript(script, options, name);
                        },
                        [this](const document::ICommandSession& changed, std::uint64_t before, const std::string& name) { return TakeOver(changed, before, name); },
                        [this]() { TellChange(); }};
        for (auto& tool : moreTools_(host)) {
            server_->AddTool(std::move(tool));
        }
    }
}

// The chat begins and ends its jobs itself, so its server has no tools for them.
void AssistantConnection::StartInside() {
    MakeServer();
    thread_ = std::make_unique<QThread>();
    thread_->setStackSize(kStackSize);
    inside_ = new QObject;
    inside_->moveToThread(thread_.get());
    connect(thread_.get(), &QThread::finished, inside_, &QObject::deleteLater);
    thread_->start();
}

void AssistantConnection::Call(const QString& method, const QJsonObject& params, std::function<void(const QJsonObject&, const QString&)> done) {
    const QJsonObject request{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}};
    QMetaObject::invokeMethod(inside_, [this, request, done = std::move(done)]() {
        const auto reply = Parse(server_->HandleJsonRpc(QJsonDocument(request).toJson(QJsonDocument::Compact).toStdString()));
        QMetaObject::invokeMethod(this, [reply, done]() { done(reply["result"].toObject(), reply["error"].toObject()["message"].toString()); }, Qt::QueuedConnection);
    });
}

void AssistantConnection::BeginJob(const QString& name) {
    EndJob();
    job_.Begin(name.toStdString());
}

bool AssistantConnection::Start(int port) {
    MakeServer();
    AddJobTools(*server_);
    std::promise<int> listening;
    auto started = listening.get_future();
    thread_.reset(QThread::create([this, port, &listening]() {
        bool told = false;
        const bool ran = server_->RunHttpServer(port, stop_, [&](int used) {
            told = true;
            listening.set_value(used);
        });
        if (!ran && !told) {
            listening.set_value(0);
        }
    }));
    thread_->setStackSize(kStackSize);
    thread_->start();
    port_ = started.get();
    if (port_ == 0) {
        End();
        emit StateChanged();
        return false;
    }
#ifdef SPARK3D_HAS_MCP_BRIDGE
    TellBridge();
#endif
    emit StateChanged();
    return true;
}

#ifdef SPARK3D_HAS_MCP_BRIDGE
// The Claude desktop app asks for the tools when it starts, and SPARK3D can be closed then.
void AssistantConnection::TellBridge() {
    QJsonObject replies;
    for (const auto* method : {"initialize", "tools/list", "prompts/list"}) {
        const QJsonObject request{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", QJsonObject()}};
        replies[QLatin1String(method)] = Parse(server_->HandleJsonRpc(QJsonDocument(request).toJson(QJsonDocument::Compact).toStdString()))["result"];
    }
    services::mcp::WriteConnectionInfo(services::mcp::ConnectionFile(), {port_, QJsonDocument(replies).toJson(QJsonDocument::Compact).toStdString()});
}
#endif

void AssistantConnection::Stop() {
    const bool wasRunning = IsRunning();
    End();
    if (wasRunning) {
        emit StateChanged();
    }
}

void AssistantConnection::Pause() {
    ++pauses_;
    paused_ = true;
    EndJob();
    emit StateChanged();
}

void AssistantConnection::Continue() {
    paused_ = false;
    emit StateChanged();
}

QString AssistantConnection::PausedReason() {
    return tr("The person pressed Stop in Spark Designer, so nothing can be changed until they press Continue there. Do not try again before they say so.");
}

void AssistantConnection::End() {
    if (!thread_) {
        return;
    }
    stop_ = true;
    thread_->quit(); // For the one of StartInside()
    thread_->wait();
    thread_.reset();
    inside_ = nullptr;
    server_.reset();
    painter_.reset();
    job_.Forget();
    port_ = 0;
}

bool AssistantConnection::OnDocumentThread(const std::function<void()>& action) {
    struct Shared {
        std::mutex mutex;
        std::condition_variable changed;
        bool givenUp = false;
        bool done = false;
        std::exception_ptr problem;
    };
    const auto shared = std::make_shared<Shared>();
    QMetaObject::invokeMethod(this, [shared, &action]() {
        const std::lock_guard lock(shared->mutex);
        if (!shared->givenUp) { // Else `action` is gone.
            try {
                action();
            } catch (...) {
                shared->problem = std::current_exception(); // The server answers with it.
            }
            shared->done = true;
            shared->changed.notify_all();
        } }, Qt::QueuedConnection);
    // Stop() waits for this thread, so waiting for the other one without end would block both.
    for (;;) {
        std::unique_lock lock(shared->mutex);
        if (shared->changed.wait_for(lock, kStopCheck, [&]() { return shared->done; })) {
            if (shared->problem) {
                std::rethrow_exception(shared->problem);
            }
            return true;
        }
        if (stop_) {
            shared->givenUp = true;
            return false;
        }
    }
}

void AssistantConnection::AddTools(services::mcp::McpServer& server) {
    server.AddTool({"look", "A picture of the model as it is now. It can be cut open, and faces or edges can be colored to find out which is which",
                    kPictureSchema, false, [this](const std::string& arguments) {
                        ToolAnswer answer;
                        return OnDocumentThread([&]() { answer = DrawPicture(arguments); }) ? answer : Failed(tr("Spark Designer has stopped the connection"));
                    }});
    server.AddTool({"run_script",
                    "Runs a script in JavaScript that builds or changes the part, as one step for undo. Use it for many features at once and for "
                    "calculations. print() writes to the answer. Example: const s = model.sketch(\"XY\", {kind: \"rectangle\", center: [0, 0], width: 60, "
                    "height: 40}); const plate = model.extrude(s, 5, {name: \"Plate\"}).body; model.hole(plate.face(\"top\"), 6, {at: [10, 0, 5], depth: 4}); "
                    "model.fillet(plate.edges(e => e.kind === \"line\" && e.start[2] !== e.end[2]), 3); print(plate.volume). A sketch with several shapes takes them as a list: "
                    "model.sketch(\"XY\", [{kind: ...}, {kind: ...}]). model.add({type: ...}) takes the fields of add_feature. When the script fails, the part stays as it was",
                    kScriptSchema, true, [this](const std::string& arguments) { return RunScript(Parse(arguments)["script"].toString(), {}, "Script"); }});
#ifdef SPARK3D_HAS_RECOGNITION
    server.AddTool({"find_features",
                    "Finds the holes, extrusions, pockets, fillets and chamfers of a body that was imported from a file or made from a 3D scan, and puts them "
                    "in its place as features that can be edited. Answers with what it found and how far the result is from the original. When complete "
                    "is false, the first feature is a fixed shape that holds what could not be explained. Can take a minute",
                    kBodySchema, true, [this](const std::string& arguments) { return FindFeatures(arguments); }});
#endif
}

void AssistantConnection::TellChange() {
    emit DocumentChanged(); // What listens can change the document too.
    job_.NoteChange();
}

AssistantJob::Outcome AssistantConnection::EndJob() {
    if (job_.IsOpen() && !busy_().isEmpty()) { // Undo would pull the document away from under an open command.
        job_.Forget();
        return AssistantJob::Outcome::KeptApart;
    }
    const auto before = session_.ContentId();
    const auto outcome = job_.End();
    if (outcome == AssistantJob::Outcome::Joined) {
        emit StepsJoined(before, session_.ContentId());
        emit DocumentChanged();
    }
    return outcome;
}

void AssistantConnection::AddJobTools(services::mcp::McpServer& server) {
    server.AddTool({"begin_job",
                    "Call this before a task that takes several changes. The person sees each change at once, and end_job then makes one step for "
                    "undo of them. A job that is still open ends first",
                    kJobSchema, true, [this](const std::string& arguments) {
                        const bool ran = OnDocumentThread([&]() {
                            EndJob();
                            job_.Begin(Parse(arguments)["name"].toString().simplified().toStdString());
                        });
                        return ran ? ToolAnswer{true, tr("The job has begun").toStdString(), {}} : Failed(tr("Spark Designer has stopped the connection"));
                    }});
    server.AddTool({"end_job", "Call this when the task of begin_job is finished, also when it failed", R"({"type": "object", "properties": {}})", true,
                    [this](const std::string&) {
                        auto outcome = AssistantJob::Outcome::NoJob;
                        if (!OnDocumentThread([&]() { outcome = EndJob(); })) {
                            return Failed(tr("Spark Designer has stopped the connection"));
                        }
                        switch (outcome) {
                        case AssistantJob::Outcome::NoJob:
                            return Failed(tr("No job is open. It also ends when the person presses Stop"));
                        case AssistantJob::Outcome::Unchanged:
                            return ToolAnswer{true, tr("The job has ended. Nothing has changed").toStdString(), {}};
                        case AssistantJob::Outcome::Joined:
                            return ToolAnswer{true, tr("The job has ended. It is one step for undo").toStdString(), {}};
                        case AssistantJob::Outcome::KeptApart:
                            break;
                        }
                        return ToolAnswer{true, tr("The job has ended. Its changes stay separate steps for undo, because the person worked on the document too, another document is shown, or there were too many").toStdString(), {}};
                    }});
}

ToolAnswer AssistantConnection::DrawPicture(const std::string& arguments) {
    const QJsonObject input = Parse(arguments);
    viewport::PictureOptions options;
    const auto view = std::find_if(kViews.begin(), kViews.end(), [&](const auto& v) { return input["view"] == QLatin1String(v.first); });
    if (view != kViews.end()) {
        options.view = view->second;
    }
    const auto bodies = session_.ListBodies();
    if (bodies.empty()) {
        return Failed(tr("There is no body yet"));
    }
    if (input.contains("bodies")) {
        const QJsonArray shown = input["bodies"].toArray();
        for (const auto& body : bodies) {
            if (!shown.contains(QString::fromStdString(body.id))) {
                options.hiddenBodies.push_back(body.id);
            }
        }
        if (options.hiddenBodies.size() == bodies.size()) {
            return Failed(tr("None of these bodies exists"));
        }
    }
    for (const auto& item : input["highlight"].toArray()) {
        viewport::SelectionInfo info;
        const std::string id = item.toString().toStdString();
        const auto slash = id.find('/');
        info.bodyId = id.substr(0, slash);
        info.kind = viewport::SelectionKind::Body;
        if (slash != std::string::npos) {
            const bool isFace = id.compare(slash, 6, "/face/") == 0;
            const auto index = isFace ? session_.ResolveFaceIndex(info.bodyId, id) : session_.ResolveEdgeIndex(info.bodyId, id);
            if (!index) {
                return Failed(tr("There is no face or edge '%1'").arg(item.toString()));
            }
            info.kind = isFace ? viewport::SelectionKind::Face : viewport::SelectionKind::Edge;
            info.subId = id;
            info.occtIndex = *index;
        }
        options.highlighted.push_back(std::move(info));
    }
    if (input.contains("cut")) {
        const double offset = input["offset"].toDouble();
        const QString plane = input["cut"].toString();
        // The side that faces the viewer is left out. For the other views, it is the one that faces
        // the isometric view.
        const double x = options.view == StandardView::Left ? -1.0 : 1.0;
        const double y = options.view == StandardView::Back ? 1.0 : -1.0;
        const double z = options.view == StandardView::Bottom ? -1.0 : 1.0;
        options.section = plane == QLatin1String("XY")   ? kernel::Plane3{{0.0, 0.0, offset}, {0.0, 0.0, z}, {1.0, 0.0, 0.0}}
                          : plane == QLatin1String("XZ") ? kernel::Plane3{{0.0, offset, 0.0}, {0.0, y, 0.0}, {1.0, 0.0, 0.0}}
                                                         : kernel::Plane3{{offset, 0.0, 0.0}, {x, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    }

    // The painter has an OpenGL context of its own. Afterwards Qt expects its own one again.
    QOpenGLContext* const current = QOpenGLContext::currentContext();
    QSurface* const surface = current ? current->surface() : nullptr;
    if (!painter_) {
        painter_ = std::make_unique<viewport::PicturePainter>();
    }
    const auto picture = painter_->Draw(session_, options);
    if (current) {
        current->makeCurrent(surface);
    }
    if (!picture) {
        return Failed(QString::fromStdString(picture.error));
    }
    const QImage image(picture.value.rgb.data(), picture.value.width, picture.value.height, picture.value.width * 3, QImage::Format_RGB888);
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        return Failed(tr("The picture could not be written"));
    }
    return {true, {}, png.toBase64().toStdString()};
}

// The script runs in the thread of the request, on a copy, so that the window stays usable.
ToolAnswer AssistantConnection::RunScript(const QString& script, const services::scripting::ScriptOptions& options, const std::string& name) {
    const QString stopped = tr("Spark Designer has stopped the connection");
    std::unique_ptr<document::ICommandSession> copy;
    std::uint64_t before = 0;
    if (!OnDocumentThread([&]() {
            before = session_.ContentId();
            copy = session_.Copy();
        })) {
        return Failed(stopped);
    }
    const auto copied = copy->ContentId();

    services::scripting::ScriptRunner runner;
    std::mutex mutex;
    std::condition_variable changed;
    bool finished = false;
    std::atomic<bool> tookTooLong = false;
    std::thread watch([&]() {
        const auto end = std::chrono::steady_clock::now() + kLongestScript;
        std::unique_lock lock(mutex);
        while (!changed.wait_for(lock, kStopCheck, [&]() { return finished; })) {
            tookTooLong = std::chrono::steady_clock::now() > end;
            if (stop_ || tookTooLong || IsCallStopped()) {
                runner.Stop();
            }
        }
    });
    QStringList output;
    qsizetype length = 0;
    const auto result = runner.Run(script, *copy, [&](const QString& line) {
        length += line.size();
        if (length <= kMostOutput) {
            output << line;
        }
    }, options);
    {
        const std::lock_guard lock(mutex);
        finished = true;
    }
    changed.notify_all();
    watch.join();

    if (length > kMostOutput) {
        output << tr("(The rest of the output was left out)");
    }
    if (!result.ok) {
        const QString reason = tookTooLong       ? tr("The script took too long and was stopped")
                               : result.stopped  ? (stop_ ? stopped : PausedReason())
                               : result.line > 0 ? tr("Line %1: %2").arg(result.line).arg(result.error)
                                                 : result.error;
        output << reason << tr("The part has not changed.");
        return Failed(output.join(QLatin1Char('\n')));
    }
    if (copy->ContentId() != copied) {
        if (const QString problem = TakeOver(*copy, before, name); !problem.isEmpty()) {
            return Failed(problem);
        }
    }
    return {true, output.isEmpty() ? tr("Done").toStdString() : output.join(QLatin1Char('\n')).toStdString(), {}};
}

QString AssistantConnection::TakeOver(const document::ICommandSession& changed, std::uint64_t before, const std::string& name) {
    QString problem;
    const bool ran = OnDocumentThread([&]() {
        if (IsCallStopped()) {
            problem = PausedReason();
            return;
        }
        if (session_.ContentId() != before) {
            problem = tr("The person changed the part meanwhile, so the result was not used. Look at the part again and repeat this");
            return;
        }
        if (problem = busy_(); !problem.isEmpty()) { // They can have opened a command meanwhile.
            return;
        }
        const auto taken = session_.Adopt(name, changed);
        if (!taken.ok) {
            problem = QString::fromStdString(taken.error);
            return;
        }
        TellChange();
    });
    return ran ? problem : tr("Spark Designer has stopped the connection");
}

// Also in the thread of the request, because a large part can take most of a minute.
ToolAnswer AssistantConnection::FindFeatures([[maybe_unused]] const std::string& arguments) {
#ifdef SPARK3D_HAS_RECOGNITION
    std::unique_ptr<document::ICommandSession> copy;
    std::uint64_t before = 0;
    if (!OnDocumentThread([&]() {
            before = session_.ContentId();
            copy = session_.Copy();
        })) {
        return Failed(tr("Spark Designer has stopped the connection"));
    }
    const auto bodies = copy->ListBodies();
    std::string body = Parse(arguments)["body"].toString().toStdString();
    if (body.empty() && bodies.size() == 1) {
        body = bodies.front().id;
    }
    if (std::none_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == body; })) {
        return Failed(tr("Give the ID of a body from list_bodies"));
    }
    const std::string import = recognition::ImportOf(*copy, body);
    const std::string scanSolid = import.empty() ? recognition::ScanSolidOf(*copy, body) : std::string();
    if (import.empty() && scanSolid.empty()) {
        return Failed(tr("This body was made here and already has its features"));
    }

    std::atomic<bool> cancelled = false;
    std::promise<void> finished;
    std::thread watch([&, done = finished.get_future()]() {
        while (done.wait_for(kStopCheck) != std::future_status::ready) {
            if (stop_ || IsCallStopped()) {
                cancelled = true;
            }
        }
    });
    auto found = kernel::Result<recognition::Recognition>::Failure({}); // This thread has the stack that it needs.
    recognition::ScanRecognition scan;
    if (scanSolid.empty()) {
        found = recognition::RecognizeImport(*copy, import, &cancelled);
    } else {
        recognition::ScanRecognitionOptions options;
        options.cancelled = &cancelled;
        if (auto fromScan = recognition::RecognizeScan(*copy, scanSolid, options)) {
            scan = std::move(fromScan.value);
            found = kernel::Result<recognition::Recognition>::Success(scan.found);
        } else {
            found.error = fromScan.error;
        }
    }
    finished.set_value();
    watch.join();
    if (!found) {
        return Failed(IsCallStopped() ? PausedReason() : QString::fromStdString(found.error));
    }
    if (const auto replaced = scanSolid.empty() ? recognition::UseFeatures(*copy, import, found.value) : recognition::UseScanFeatures(*copy, scan); !replaced.ok) {
        return Failed(QString::fromStdString(replaced.error));
    }
    if (const QString problem = TakeOver(*copy, before, "Find Features"); !problem.isEmpty()) {
        return Failed(problem);
    }
    const auto& counts = found.value.counts;
    const auto& difference = found.value.comparison;
    const QJsonObject answer{
        {"found", QJsonObject{{"extrusions", counts.extrusions}, {"revolutions", counts.revolutions}, {"shells", counts.shells}, {"sweeps", counts.sweeps}, {"lofts", counts.lofts}, {"coils", counts.coils}, {"pockets", counts.pockets}, {"holes", counts.holes}, {"fillets", counts.fillets}, {"chamfers", counts.chamfers}, {"patterns", counts.patterns}}},
        {"complete", found.value.complete}, // Else the first feature is a fixed shape with the rest.
        {"matches", difference.Matches()},
        {"originalVolume", difference.originalVolume},
        {"rebuiltVolume", difference.rebuiltVolume},
        {"largestGap", difference.largestGap}};
    return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}};
#else
    return Failed(tr("This build cannot find features"));
#endif
}

} // namespace spark3d::ui::desktop
