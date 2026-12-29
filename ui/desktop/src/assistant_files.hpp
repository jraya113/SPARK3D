#pragma once

#include "assistant_connection.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QString>

#include <memory>
#include <vector>

namespace spark3d::ui::desktop {

/// The tools that let assistants save and export the open document, and make
/// drawings of it. They never open a window with a question, because nobody may
/// be there to answer it. Where the user would be asked, the assistant gets the
/// reason instead.
class DesktopWorkspace::AssistantFiles {
public:
    /// `host` carries out what touches the document. The tools can be used as long
    /// as `workspace` exists.
    [[nodiscard]] static std::vector<services::mcp::ExtraTool> Tools(DesktopWorkspace& workspace, const AssistantConnection::Host& host);

    struct Entry {
        std::shared_ptr<OpenDocument> document;
        QString name;
        QString file; // Empty when it was never saved
        package::OwnFile kind = package::OwnFile::Part;
        bool isModified = false;
        bool isShown = false;
    };
    /// The open documents, in the order of their tabs.
    [[nodiscard]] static std::vector<Entry> Documents(const DesktopWorkspace& workspace);
};

} // namespace spark3d::ui::desktop
