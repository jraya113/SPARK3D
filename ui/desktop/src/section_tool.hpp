#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointer>
#include <QString>

#include <optional>

class QComboBox;
class QFrame;
class QLabel;
class QPoint;
class QToolButton;
class QWidget;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

class ValueBox;

/// Cuts the 3D view open at one or two planes. The steps are those of Autodesk Inventor: pick a plane or
/// a flat face, drag the section or type its distance, and continue to the second plane of a quarter.
/// A small toolbar over the 3D view has the same commands as the right-click menu.
class SectionTool final : public QObject {
    Q_OBJECT

public:
    using Kind = viewport::SectionView::Kind;

    SectionTool(const document::ICommandSession& session, QWidget* host);

    /// Null while the 3D view is somewhere else. Ends a command that is running.
    void SetViewport(viewport::ViewportWidget* viewport);

    /// Begins with `chosen` as the first plane, or asks for it.
    void Start(Kind kind, const std::optional<kernel::Plane3>& chosen);
    [[nodiscard]] bool IsRunning() const noexcept { return running_; }
    /// The plane that the user has picked after PlaneWanted.
    void TakePlane(const kernel::Plane3& plane);

    /// The next step: the second plane of a quarter, or the end of the command.
    void Continue();
    /// Keeps the section if it is complete, and otherwise what was there before the command.
    void Finish();
    void Cancel();
    /// Shows the whole model again.
    void EndSection();

    void Flip();
    void SetKind(Kind kind);
    /// Turning or moving with the handle.
    void SetTurning(bool on);
    void ShowMenu(const QPoint& at);
    void PlaceToolbar();

signals:
    /// Ask the user for a plane. Empty: no longer.
    void PlaneWanted(const QString& request);
    void Message(const QString& text);

private:
    [[nodiscard]] bool NeedsSecond() const;
    /// Where the plane is that the user works on now.
    [[nodiscard]] kernel::Plane3 Current() const;
    void Show();
    void ShowTools();
    void Stop();
    void Drag(viewport::SectionGrip grip, double by, bool done);
    void Roll(int steps);
    void Hold(viewport::SectionGrip grip);
    [[nodiscard]] document::LengthUnit Unit() const;
    /// How far one step of the mouse wheel moves the plane.
    [[nodiscard]] double WheelStep() const;

    const document::ICommandSession& session_;
    QPointer<viewport::ViewportWidget> viewport_;
    bool running_ = false;
    bool asking_ = false;
    Kind kind_ = Kind::Half;
    std::optional<viewport::SectionView> before_; // For Cancel
    std::optional<kernel::Plane3> first_;         // Settled, while the user works on the second plane
    std::optional<kernel::Plane3> base_;          // The plane before `value_`
    viewport::SectionGrip grip_ = viewport::SectionGrip::Move;
    double value_ = 0.0; // How far the plane is from base_: mm, or degrees
    std::optional<double> dragStart_;

    QFrame* toolbar_ = nullptr;
    QComboBox* kindChoice_ = nullptr;
    ValueBox* amount_ = nullptr;
    QToolButton* flip_ = nullptr;
    QToolButton* turn_ = nullptr;
    QToolButton* next_ = nullptr;
    QToolButton* ok_ = nullptr;
};

} // namespace spark3d::ui::desktop
