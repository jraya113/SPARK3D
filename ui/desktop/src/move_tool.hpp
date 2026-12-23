#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QPoint;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

class TurnRing;

/// Free Move and Free Rotate: takes parts out of the way by hand, whatever holds them in place. A part that
/// is held goes back with the next update.
class MoveTool final : public QObject {
    Q_OBJECT

public:
    enum class Mode { None, Move, Rotate };
    /// Where the origin and the axes of the model go for each body that is drawn away from its place.
    using Motions = std::map<std::string, kernel::Plane3>;

    struct Host {
        /// The box around a body at its place in the document.
        std::function<std::optional<kernel::BoundingBox>(const std::string& body)> box;
        /// The part can be moved.
        std::function<bool(const std::string& body)> isPart;
        /// Draws the bodies there. `done` when the user lets go.
        std::function<void(const Motions& motions, bool done)> show;
        /// What is drawn away from its place now.
        std::function<Motions()> now;
    };

    MoveTool(Host host, QObject* parent);
    ~MoveTool() override;

    void SetViewport(viewport::ViewportWidget* viewport);
    void Start(Mode mode, const std::vector<std::string>& selected);
    [[nodiscard]] Mode Current() const noexcept { return mode_; }
    [[nodiscard]] bool IsRunning() const noexcept { return mode_ != Mode::None; }
    void Finish();

    // The left button drags a body.
    void Grab(const std::string& body, const kernel::Vec3& at);
    void DragTo(const kernel::Vec3& to);
    void Drop();
    /// The user clicked a body, or nothing.
    void Choose(const std::string& body);
    void ShowMenu(const QPoint& at);
    /// Puts the ring around the part again, after the view has changed.
    void PlaceRing();

signals:
    void Message(const QString& text);

private:
    /// Turns the chosen part around a direction of the model.
    void TurnBy(const kernel::Vec3& axis, double degrees);
    void TakeRingAway();
    void ClickThroughRing(const QPoint& at);

    Host host_;
    QPointer<viewport::ViewportWidget> viewport_;
    QPointer<TurnRing> ring_;
    Mode mode_ = Mode::None;
    std::vector<std::string> bodies_; // That move together
    Motions start_;                   // When the button went down
    kernel::Vec3 grabbed_{};
    bool isDragging_ = false;
};

} // namespace spark3d::ui::desktop
