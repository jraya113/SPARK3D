#pragma once

#include "spark3d/ui/shell/command_registry.hpp"

#include <QIcon>
#include <QPoint>
#include <QRectF>
#include <QWidget>

#include <array>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Autodesk Inventor-style right-click Marking Menu: eight commands around the pointer and a short
/// list below them. Dynamically populated from CommandRegistry based on active selection &
/// workbench context.
/// A click opens the menu and a second click picks. Dragging with the right button held and
/// releasing picks in one stroke, by direction alone.
class MarkingMenuWidget : public QWidget {
    Q_OBJECT

public:
    explicit MarkingMenuWidget(QWidget* parent = nullptr);

    /// A command of the menu, for one that does not come from the registry. Without a command, its
    /// place stays empty.
    struct Entry {
        QString command;
        QString label;
        QString icon;
    };
    /// Opens the menu centered on `globalPos` with sectors computed from CommandRegistry.
    /// `repeatLabel` names the last command for the list, which leaves it out when empty.
    /// `own` takes the place of the commands around the pointer.
    void ShowAt(
        const QPoint& globalPos,
        shell::SelectionContext selection,
        shell::WorkbenchContext workbench,
        const QString& repeatLabel = {},
        const std::array<Entry, 8>* own = nullptr);

    /// Opens the menu with these commands around the pointer and in the list.
    void ShowEntries(const QPoint& globalPos, const std::array<Entry, 8>& around, const std::vector<Entry>& list);

    /// Returns currently highlighted sector [0..7], or -1 inside the dead-zone center.
    [[nodiscard]] int ActiveSector() const noexcept { return activeSector_; }
    [[nodiscard]] const std::array<std::string, 8>& SectorCommandIds() const noexcept {
        return sectorCommandIds_;
    }
    /// Where the pointer was when the menu opened, in widget coordinates.
    [[nodiscard]] QPoint Center() const noexcept;

signals:
    void CommandTriggered(const QString& commandId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct ListItem {
        QString command;
        QString label;
    };
    void Surround(const std::array<Entry, 8>& around);
    void Open(const QPoint& globalPos);
    void UpdateActive(const QPoint& localPos);
    [[nodiscard]] QRectF SectorBox(int sector) const;
    [[nodiscard]] QRectF ListBox(int item) const;

    std::array<std::string, 8> sectorCommandIds_{};
    std::array<QString, 8> sectorLabels_{};
    std::array<QIcon, 8> sectorIcons_{};
    std::vector<ListItem> list_;
    int centerY_ = 0;
    double listTop_ = 0.0; // Below the commands, or above them near the bottom of the screen
    int activeSector_ = -1;
    int activeItem_ = -1;
    bool opening_ = false; // The click that opened the menu is still held down.
};

} // namespace spark3d::ui::desktop
