#include "assistant_connection.hpp"

#include "spark3d/services/scripting/script_runner.hpp"

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOpenGLContext>
#include <QStringList>

#include <algorithm>
#include <array>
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

QJsonObject Parse(const std::string& arguments) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).object();
}

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

} // namespace

AssistantConnection::AssistantConnection(document::ICommandSession& session, std::function<QString()> busy, QObject* parent)
    : QObject(parent), session_(session), busy_(std::move(busy)) {}

AssistantConnection::~AssistantConnection() {
    Stop();
}

bool AssistantConnection::Start(int port) {
    Stop();
    stop_ = false;
    server_ = std::make_unique<services::mcp::McpServer>(session_, [this]() { emit DocumentChanged(); });
    server_->SetDocumentThread([this](const std::function<void()>& action) { return OnDocumentThread(action); });
    server_->SetChangeGate([this]() {
        return (readOnly_ ? tr("The person allows looking at the document only. They can change that in the AI Assistant window of SPARK3D.") : busy_()).toStdString();
    });
    server_->SetCallLog([this](const std::string& tool, bool ok, const std::string& error) {
        emit ToolUsed(QString::fromStdString(tool), ok ? QString() : QString::fromStdString(error));
    });
    AddTools(*server_);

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
        Stop();
        return false;
    }
    return true;
}

void AssistantConnection::Stop() {
    if (!thread_) {
        return;
    }
    stop_ = true;
    thread_->wait();
    thread_.reset();
    server_.reset();
    painter_.reset();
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
                        return OnDocumentThread([&]() { answer = DrawPicture(arguments); }) ? answer : Failed(tr("SPARK3D has stopped the connection"));
                    }});
    server.AddTool({"run_script",
                    "Runs a script in JavaScript that builds or changes the part, as one step for undo. Use it for many features at once and for "
                    "calculations. print() writes to the answer. Example: const s = model.sketch(\"XY\", {kind: \"rectangle\", center: [0, 0], width: 60, "
                    "height: 40}); const plate = model.extrude(s, 5, {name: \"Plate\"}).body; model.hole(plate.face(\"top\"), 6, {at: [10, 0, 5], depth: 4}); "
                    "model.fillet(plate.edges(e => e.kind === \"line\" && e.start[2] !== e.end[2]), 3); print(plate.volume). model.add({type: ...}) takes the "
                    "fields of add_feature. When the script fails, the part stays as it was",
                    kScriptSchema, true, [this](const std::string& arguments) { return RunScript(arguments); }});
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
ToolAnswer AssistantConnection::RunScript(const std::string& arguments) {
    const QString stopped = tr("SPARK3D has stopped the connection");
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
            if (stop_ || tookTooLong) {
                runner.Stop();
            }
        }
    });
    QStringList output;
    qsizetype length = 0;
    const auto result = runner.Run(Parse(arguments)["script"].toString(), *copy, [&](const QString& line) {
        length += line.size();
        if (length <= kMostOutput) {
            output << line;
        }
    });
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
        const QString reason = tookTooLong      ? tr("The script took too long and was stopped")
                               : result.stopped ? stopped
                               : result.line > 0 ? tr("Line %1: %2").arg(result.line).arg(result.error)
                                                 : result.error;
        output << reason << tr("The part has not changed.");
        return Failed(output.join(QLatin1Char('\n')));
    }
    if (copy->ContentId() != copied) {
        QString problem;
        const bool ran = OnDocumentThread([&]() {
            if (session_.ContentId() != before) {
                problem = tr("The person changed the part while the script ran, so its result was not used. Look at the part again and repeat the script");
                return;
            }
            if (problem = busy_(); !problem.isEmpty()) { // They can have opened a command meanwhile.
                return;
            }
            const auto taken = session_.Adopt("Script", *copy);
            if (!taken.ok) {
                problem = QString::fromStdString(taken.error);
                return;
            }
            emit DocumentChanged();
        });
        if (!ran || !problem.isEmpty()) {
            return Failed(ran ? problem : stopped);
        }
    }
    return {true, output.isEmpty() ? tr("Done").toStdString() : output.join(QLatin1Char('\n')).toStdString(), {}};
}

} // namespace spark3d::ui::desktop
