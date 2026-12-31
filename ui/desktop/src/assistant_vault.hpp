#pragma once

#include "assistant_connection.hpp"

#include <functional>
#include <vector>

namespace spark3d::ui::desktop {

class PdmPage;

/// The tools that let assistants look into the vault that the person is connected to, with the rights of that person.
/// They can write a comment and open a file. Releasing and everything else that others rely on stays with people.
/// `page` may return nothing, and runs on the thread of the document like everything in `run`.
[[nodiscard]] std::vector<services::mcp::ExtraTool> VaultTools(std::function<PdmPage*()> page, AssistantConnection::Runner run);

} // namespace spark3d::ui::desktop
