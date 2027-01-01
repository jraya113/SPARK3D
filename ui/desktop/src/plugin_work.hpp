#pragma once

#include "spark3d/document/component.hpp"
#include "spark3d/services/plugins/plugin.hpp"
#include "spark3d/services/scripting/script_runner.hpp"
#include "spark3d/trade/builders.hpp"

#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace spark3d::ui::desktop {

/// What a command of a plugin does to a copy of the document, once it has the answers.
class PluginWork {
public:
    using Print = std::function<void(const QString& text)>;

    virtual ~PluginWork() = default;
    /// In a thread of its own. `answers` is a JSON object with the names of the fields.
    virtual services::scripting::ScriptResult Run(document::ICommandSession& copy, const QString& answers, const Print& print) = 0;
    /// From any thread. Can be too early, when Run has not begun yet.
    virtual void Stop() = 0;
};

/// Runs a script, which can come from a stranger.
class ScriptWork final : public PluginWork {
public:
    explicit ScriptWork(QString script) : script_(std::move(script)) {}
    services::scripting::ScriptResult Run(document::ICommandSession& copy, const QString& answers, const Print& print) override;
    void Stop() override { runner_.Stop(); }

private:
    QString script_;
    services::scripting::ScriptRunner runner_;
};

/// Lets a builder of core/trade work. In a part it makes bodies. In an assembly it makes parts that exist only in memory
/// at first, and places them.
class BuilderWork final : public PluginWork {
public:
    BuilderWork(std::string builder, bool isAssembly)
        : builder_(std::move(builder)),
          isAssembly_(isAssembly) {}
    services::scripting::ScriptResult Run(document::ICommandSession& copy, const QString& answers, const Print& print) override;
    void Stop() override { stopped_ = true; }

    /// After Run, in an assembly: what is to be saved, and where it goes. The states are in the order of Design::parts.
    [[nodiscard]] const trade::Design& Design() const { return design_; }
    [[nodiscard]] const std::vector<document::DocumentState>& Parts() const { return parts_; }

private:
    std::string Place(document::ICommandSession& copy, const trade::ShouldStop& stop);

    std::string builder_;
    bool isAssembly_;
    std::atomic<bool> stopped_ = false;
    trade::Design design_;
    std::vector<document::DocumentState> parts_;
};

[[nodiscard]] std::unique_ptr<PluginWork> MakeWork(const services::plugins::Command& command, bool isAssembly);

} // namespace spark3d::ui::desktop
