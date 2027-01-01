#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QObject>
#include <QString>

#include <functional>
#include <string>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Dimensions, notes, balloons and pictures on a sheet.
class DrawingItemCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingItemCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void OnEditDrawingItem(int id);
    /// Asks for the text of a note. One without an ID is new.
    void EditDrawingNote(drawing::Note note);
    /// Asks for the texts of a sign. One without an ID is new.
    void EditDrawingSymbol(drawing::Symbol symbol);
    void OnAutoDimension();
    void OnArrangeDimensions();
    void OnAutoBalloon();
    void OnAlignBalloons();
    void OnInsertSheetPicture();
    /// Puts the sizes that the part was made with on the sheet.
    void OnRetrieveDimensions();

private:
    friend class DimensionEditing; // The panel of a dimension of a drawing
    struct SizeInPart {
        double value = 0.0;
        QString formula;
        QString feature;
        QString problem; // Why it cannot be changed here
    };
    void EditDrawingDimension(int id);
    void EditDrawingSketch(int id);
    void EditDrawingPicture(int id);
    /// Lets `use` work on the document that a view shows. Says why when it is not open.
    [[nodiscard]] QString WithDrawnDocument(int source, const std::function<void()>& use);
    /// A size of the document in the session, by the ID of drawing::ModelDimension.
    [[nodiscard]] SizeInPart SizeOfPart(const std::string& id) const;
    /// Changes the part that the view shows. False when it stays as it was.
    bool ChangeSizeOfPart(int source, const std::string& id, double value, const QString& formula);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
