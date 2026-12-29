#pragma once

#include "spark3d/ui/shell/ribbon_presets.hpp"

#include <QObject>
#include <QString>

#include <vector>

class QMenu;
class QTabWidget;
class QToolButton;

namespace spark3d::ui::desktop {

/// Shows the tabs, panels and buttons of the ribbon that fit the trade and the level of the user.
/// Both are kept in the settings. Hidden commands still run from the command search and by their keys.
class RibbonPresetController final : public QObject {
    Q_OBJECT

public:
    /// `tabs` are those that may lose something. `button` opens the list of trades and levels.
    RibbonPresetController(QTabWidget& ribbon, std::vector<int> tabs, QToolButton& button);
    /// The one of this ribbon, or null while the ribbon is being built.
    [[nodiscard]] static RibbonPresetController* Of(const QTabWidget& ribbon);

    [[nodiscard]] shell::Trade CurrentTrade() const noexcept { return trade_; }
    [[nodiscard]] shell::Level CurrentLevel() const noexcept { return level_; }
    void Choose(shell::Trade trade, shell::Level level);
    [[nodiscard]] bool ShowsTab(int tab) const;
    /// The tab that a part begins with.
    [[nodiscard]] QString FirstPartTab() const;

signals:
    void Changed();

private:
    void FillMenu(QMenu& menu);
    void Apply();
    /// The English name of a tab or panel, which the presets know.
    [[nodiscard]] std::string PlaceOf(int tab, const QString& panel = {}, const QString& command = {}) const;

    QTabWidget& ribbon_;
    std::vector<int> tabs_;
    shell::Trade trade_ = shell::Trade::General;
    shell::Level level_ = shell::Level::Expert;
};

} // namespace spark3d::ui::desktop
