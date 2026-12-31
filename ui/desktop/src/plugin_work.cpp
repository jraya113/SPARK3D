#include "plugin_work.hpp"

#include "plugin_controller.hpp"

#include <chrono>
#include <utility>

namespace spark3d::ui::desktop {

using services::scripting::ScriptResult;

namespace {

constexpr std::chrono::seconds kLongest{120};

} // namespace

ScriptResult ScriptWork::Run(document::ICommandSession& copy, const QString& answers, const Print& print) {
    return runner_.Run(script_, copy, print, {answers, kLongest, PluginController::kMostFeatures});
}

ScriptResult BuilderWork::Run(document::ICommandSession& copy, const QString& answers, const Print& print) {
    const auto end = std::chrono::steady_clock::now() + kLongest;
    ScriptResult result;
    const auto stop = [&]() {
        result.tookTooLong = std::chrono::steady_clock::now() > end;
        return stopped_ || result.tookTooLong;
    };
    auto design = trade::Plan(builder_, answers.toStdString(), copy);
    std::string error = design.error;
    if (design) {
        design_ = std::move(design.value);
        if (isAssembly_) {
            error = Place(copy, stop);
        } else {
            error = trade::BuildInPart(design_, copy, stop).error;
        }
    }
    result.ok = error.empty();
    result.stopped = !result.ok && stop();
    result.error = result.tookTooLong ? PluginController::tr("This took too long and was stopped") : QString::fromStdString(error);
    if (result.ok) {
        print(QString::fromStdString(design_.note));
    }
    return result;
}

std::string BuilderWork::Place(document::ICommandSession& copy, const trade::ShouldStop& stop) {
    document::ComponentLibrary library; // Of its own, so that nothing else sees the parts before they are saved
    std::vector<std::string> files;
    parts_.clear();
    for (const auto& part : design_.parts) {
        if (stop()) {
            return "Stopped";
        }
        auto state = trade::BuildAlone(part);
        if (!state) {
            return state.error;
        }
        parts_.push_back(state.value);
        files.push_back(part.name);
        library.Drafts().Put(files.back(), std::move(state.value));
    }
    const auto placed = trade::Components(design_, files, library, copy);
    return placed ? copy.AddFeatures(placed.value).error : placed.error;
}

std::unique_ptr<PluginWork> MakeWork(const services::plugins::Command& command, bool isAssembly) {
    if (!command.builder.empty()) {
        return std::make_unique<BuilderWork>(command.builder, isAssembly);
    }
    return std::make_unique<ScriptWork>(QString::fromStdString(command.script));
}

} // namespace spark3d::ui::desktop
