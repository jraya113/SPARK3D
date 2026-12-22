#pragma once

#include <QString>

#include <functional>
#include <vector>

class QToolButton;
class QWidget;

namespace spark3d::ui::desktop {

struct RibbonItem {
    QString name; // Object name, so that tests and shortcuts can find the button
    QString text;
    QString icon;
    std::function<void()> onClick;
};

struct RibbonGroup {
    QString caption;
    std::vector<QWidget*> items;
};

[[nodiscard]] QToolButton* MakeLargeButton(QWidget* parent, const QString& text, const QString& icon);
[[nodiscard]] QToolButton* MakeLargeButton(QWidget* parent, const RibbonItem& item);

/// Up to three small buttons under each other.
[[nodiscard]] QWidget* MakeSmallButtons(QWidget* parent, const std::vector<RibbonItem>& items);

[[nodiscard]] QWidget* MakeRibbonTab(QWidget* parent, const std::vector<RibbonGroup>& groups);

} // namespace spark3d::ui::desktop
