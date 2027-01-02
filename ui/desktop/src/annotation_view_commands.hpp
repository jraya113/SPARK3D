#pragma once

#include <QObject>
#include <QString>

#include <optional>

class QMenu;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Design views that show only some of the annotations, such as one for each side of a part.
class AnnotationViewCommands final : public QObject {
    Q_OBJECT

public:
    explicit AnnotationViewCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// Keeps the camera, the section, what is hidden, and the annotations that are chosen.
    void OnNewView();
    /// Lets the user check what the view that is shown has.
    void OnChooseAnnotations();
    /// The actions of an annotation that are about the view that is shown.
    void AddActions(QMenu& menu, int annotation);

private:
    /// Puts an annotation into the view that is shown, or takes it out.
    void SetInView(int annotation, bool isShown);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
