#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDateTime>
#include <QString>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// Only in the state of a drawing in a file of its own, so that an automatic copy is known as one.
inline constexpr const char* kDrawingFileProperty = "drawingFile";
inline const QString kDrawingFileEnding = QStringLiteral(".spark3ddraw");

/// Something that an overlay view can move: an exploded view, a joint or a parameter.
struct DesktopWorkspace::OverlayChoice {
    QString name;
    drawing::Overlay now; // With the value in the document
};

/// A part, an assembly or a presentation, as the drawing shows it.
struct DesktopWorkspace::DrawnModel {
    enum class Kind { Part,
                      Assembly,
                      Presentation };
    QString file;
    QString error; // Why it cannot be shown
    Kind kind = Kind::Part;
    std::shared_ptr<drawing::Model> model;
    drawing::DocumentInfo info;
    std::vector<std::pair<QString, int>> arrangements; // See DrawingArrangements
    int shown = 0;                                     // The arrangement to start with
    std::vector<OverlayChoice> overlays;
    std::vector<std::pair<std::string, QString>> bodies; // Their IDs in the drawing, and names
    // What it was made from: the content of an open document, or these files.
    QString stamp;
    std::vector<std::pair<QString, QDateTime>> files;
};

struct DesktopWorkspace::DrawingFile {
    /// By the ID of drawing::Source. Those that the drawing no longer shows stay, because an undo brings them back.
    std::map<int, DrawnModel> models;
    std::shared_ptr<const drawing::Model> all; // Of all of them. Null until it is needed
    QString latest;                            // The file that Base View offers first
};

} // namespace spark3d::ui::desktop
