#pragma once

#include <QObject>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// What takes the place of a drawing for people who make, measure, or buy a part: a web page, a list for the inspection,
/// and the check whether every face is described.
class AnnotationReports final : public QObject {
    Q_OBJECT

public:
    explicit AnnotationReports(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// Saves the model with its annotations and views as one file that every web browser opens.
    void OnSaveWebPage();
    /// Numbers what has to be measured, and saves it as a table or as a QIF file.
    void OnInspectionList();
    /// Colors the faces by whether the annotations say enough about them.
    void OnCheckControl();

private:
    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
