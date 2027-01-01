#pragma once

#include "assistant_connection.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <string>

// How the tools for assistants read what they are asked and give their answers.
namespace spark3d::ui::desktop::answers {

using services::mcp::ExtraTool;
using services::mcp::ToolAnswer;
using Host = AssistantConnection::Host;

/// A part of the work in the thread of the document. Nothing when it has to be
/// called again a little later.
using Step = std::function<std::optional<ToolAnswer>()>;

[[nodiscard]] QString Tr(const char* text);
[[nodiscard]] QJsonObject Parse(const std::string& arguments);
[[nodiscard]] ToolAnswer Failed(const QString& reason);
[[nodiscard]] ToolAnswer Done(const QJsonObject& answer);
/// Calls `step` until it has an answer. The window stays usable in between.
[[nodiscard]] ToolAnswer Repeat(const Host& host, const Step& step, const std::function<void()>& giveUp = {});
[[nodiscard]] QJsonObject About(const QString& file);
[[nodiscard]] QJsonArray ToJson(const QStringList& texts);

} // namespace spark3d::ui::desktop::answers
