#pragma once

#include "assistant_answers.hpp"
#include "assistant_files.hpp"
#include "assistant_paths.hpp"
#include "spark3d/drawing/drawing_file.hpp"

#include <QJsonObject>
#include <QString>

#include <memory>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

/// Makes drawings for assistants, shows them as pictures, and writes them to files.
class DesktopWorkspace::AssistantFiles::Drawings {
public:
    Drawings(DesktopWorkspace& workspace, answers::Host host, std::shared_ptr<FileLimits> limits);

    [[nodiscard]] answers::ToolAnswer Make(const QJsonObject& input) const;
    [[nodiscard]] answers::ToolAnswer Look(const QJsonObject& input) const;
    [[nodiscard]] answers::ToolAnswer Export(const QJsonObject& input) const;

private:
    /// What has been done of a new sheet
    struct Work;
    struct Composed {
        std::vector<drawing::SheetGraphics> sheets;
        QString error;
        bool isPending = false;
    };

    /// Starts a drawing in a tab of its own, unless one is shown. Returns why not, or an empty text.
    [[nodiscard]] QString StartDrawing(const QJsonObject& input) const;
    /// What the next sheet shows. `asked` is empty for the same as before.
    [[nodiscard]] WantedPath FileToDraw(const QString& asked) const;
    /// Starts the drawing and finds its model. Returns why not, or an empty text.
    [[nodiscard]] QString Begin(Work& work, const QJsonObject& input) const;
    /// Nothing while the views are still being calculated
    [[nodiscard]] std::optional<answers::ToolAnswer> MakeSheet(Work& work, const QJsonObject& input) const;
    /// Closes a drawing that was started for nothing.
    void Close(const Work& work) const;
    /// The sheets of the drawing that is shown, as soon as their views are finished. `one` counts from 1, and 0 stands
    /// for the sheet that is shown. Without it: all that belong into a PDF file.
    [[nodiscard]] Composed Compose(std::optional<int> one) const;

    DesktopWorkspace& workspace_;
    answers::Host host_;
    std::shared_ptr<FileLimits> limits_;
};

} // namespace spark3d::ui::desktop
