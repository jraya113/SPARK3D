#pragma once

#include "assistant_connection.hpp"
#include "assistant_paths.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <memory>
#include <optional>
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

private:
    class Drawings;

    [[nodiscard]] static QJsonArray List(const DesktopWorkspace& workspace);
    /// Shows an open document by its name or file. Returns why not, if it can't.
    [[nodiscard]] static std::optional<QString> Show(DesktopWorkspace& workspace, const QString& asked);
    /// The folder of the open document, where files go that are named without one
    [[nodiscard]] static QString FolderOf(const DesktopWorkspace& workspace);
    [[nodiscard]] static services::mcp::ToolAnswer Save(DesktopWorkspace& workspace, FileLimits& limits, const QJsonObject& input);
    [[nodiscard]] static services::mcp::ToolAnswer ExportModel(DesktopWorkspace& workspace, FileLimits& limits, const QJsonObject& input);
};

} // namespace spark3d::ui::desktop
