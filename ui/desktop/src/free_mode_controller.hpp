#pragma once

#include "spark3d/document/assembly_state.hpp"
#include "spark3d/motion/live_motion.hpp"

#include <QObject>
#include <QTimer>

#include <memory>
#include <vector>

class QComboBox;
class QFrame;
class QToolButton;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Free Mode: lets the whole assembly go, so that its parts fall and swing on their joints in real time and can be
/// taken with the mouse. Afterwards everything goes back, unless the user keeps the position.
class FreeModeController final : public QObject {
    Q_OBJECT

public:
    explicit FreeModeController(DesktopWorkspace& workspace);
    ~FreeModeController() override;

    /// Null while the window is still being built.
    [[nodiscard]] static FreeModeController* Of(const DesktopWorkspace& workspace);

    [[nodiscard]] bool IsRunning() const { return live_ != nullptr; }
    void Start();
    /// Puts every part back exactly where it was.
    void PutBack();
    void KeepPosition();

private:
    void BuildBar();
    void PlaceBar();
    void Tick();
    void TurnGravity();
    /// As the user chose, in mm/s²
    [[nodiscard]] kernel::Vec3 Gravity() const;
    void End();

    DesktopWorkspace& workspace_;
    std::unique_ptr<motion::LiveMotion> live_;
    std::vector<document::ComponentPlace> places_;
    QTimer timer_;
    QFrame* bar_ = nullptr;
    QComboBox* gravity_ = nullptr;
    QToolButton* collides_ = nullptr;
};

} // namespace spark3d::ui::desktop
