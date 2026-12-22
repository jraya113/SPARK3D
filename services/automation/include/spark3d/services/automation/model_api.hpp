#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::services::automation {

/// One thing that a script or an AI assistant can do with a document.
struct ModelCommand {
    std::string name;
    std::string description;
    std::string schema; // JSON schema of the arguments
    bool changes = false;
};

/// The document as commands with JSON arguments and answers. Scripts and the MCP server both use
/// it, so that they can do the same things. Features and bodies may be given by ID or by the name
/// of the feature, and a flat face also by its side: "top", "bottom", "front", "back", "left" or
/// "right". Zero Qt dependencies.
class ModelApi {
public:
    explicit ModelApi(document::ICommandSession& session) : session_(session) {}

    [[nodiscard]] static const std::vector<ModelCommand>& Commands();

    /// Runs a command. The answer is JSON text, and an error says what is wrong in plain words.
    [[nodiscard]] kernel::Result<std::string> Call(const std::string& name, const std::string& arguments);

    /// The part as a script that builds it again in an empty document. Fails when the part holds
    /// something that a script cannot make, such as an imported body.
    [[nodiscard]] kernel::Result<std::string> WriteScript() const;

private:
    document::ICommandSession& session_;
};

} // namespace spark3d::services::automation
