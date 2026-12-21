#pragma once

#include "spark3d/ui/shell/command_registry.hpp"

#include <QPoint>
#include <QWidget>

#include <array>
#include <string>

namespace spark3d::ui::desktop {

/// Autodesk Inventor-style 8-sector radial right-click Marking Menu overlay.
/// Dynamically populated from CommandRegistry based on active selection & workbench context.
/// Supports both click-selection and fast right-click-and-flick gesture release execution.
class MarkingMenuWidget : public QWidget {
    Q_OBJECT

public:
    explicit MarkingMenuWidget(QWidget* parent = nullptr);

    /// Opens the menu centered on `globalPos` with sectors computed from CommandRegistry.
    void ShowAt(
        const QPoint& globalPos,
        shell::SelectionContext selection,
        shell::WorkbenchContext workbench);

    /// Returns currently highlighted sector [0..7], or -1 inside the dead-zone center.
    [[nodiscard]] int ActiveSector() const noexcept { return activeSector_; }
    [[nodiscard]] const std::array<std::string, 8>& SectorCommandIds() const noexcept {
        return sectorCommandIds_;
    }

signals:
    void CommandTriggered(const QString& commandId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void UpdateSectorFromPos(const QPoint& localPos);

    std::array<std::string, 8> sectorCommandIds_{};
    std::array<QString, 8> sectorLabels_{};
    int activeSector_ = -1;
    static constexpr int kMenuRadius = 118;
    static constexpr int kInnerDeadZone = 26;
};

} // namespace spark3d::ui::desktop
