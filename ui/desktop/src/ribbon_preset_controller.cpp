#include "ribbon_preset_controller.hpp"

#include "more_options.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/shell/program_setup.hpp"

#include <QActionGroup>
#include <QMenu>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

/// A program for buildings keeps a choice of its own, because it shares the settings with SPARK3D.
const char* TradeKey() { return shell::CurrentSetup().buildingsFirst ? "ribbon/buildingTrade" : "ribbon/trade"; }
const char* LevelKey() { return shell::CurrentSetup().buildingsFirst ? "ribbon/buildingLevel" : "ribbon/level"; }

QString KeptTrade() {
    const auto first = shell::CurrentSetup().buildingsFirst ? shell::Trade::Building : shell::Trade::General;
    return Settings().value(QLatin1String(TradeKey()), QString::fromLatin1(shell::Trades()[static_cast<std::size_t>(first)].id)).toString();
}

// For the translators: the names in shell::Trades and shell::Levels.
[[maybe_unused]] constexpr const char* kTexts[] = {
    QT_TRANSLATE_NOOP("RibbonPresetController", "General"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Every tab and panel"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Mechanical"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Machined parts, assemblies and machine elements"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Sheet Metal"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Bent and cut sheets, frames and pipes"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "3D Printing"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Printed parts, plastic parts and meshes"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Aerospace"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Surfaces, light structures, aircraft and rockets"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Building"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Buildings with their drawings, pictures and parts"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Simple"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Only what most models need"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Advanced"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "All but what only specialists use"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Expert"),
    QT_TRANSLATE_NOOP("RibbonPresetController", "Every command"),
};

/// The ribbon shows translated names, and the presets have the English ones.
std::string EnglishOf(const QString& shown) {
    static const auto kNames = shell::NamedPlaces();
    for (const auto& place : kNames) {
        std::size_t from = 0;
        for (int part = 0; part < 2 && from != std::string::npos; ++part) { // The tab and the panel
            const std::size_t to = place.find('/', from);
            const std::string name = place.substr(from, to == std::string::npos ? to : to - from);
            if (DesktopWorkspace::tr(name.c_str()) == shown) {
                return name;
            }
            from = to == std::string::npos ? to : to + 1;
        }
    }
    return shown.toStdString();
}

} // namespace

RibbonPresetController::RibbonPresetController(QTabWidget& ribbon, std::vector<int> tabs, QToolButton& button)
    : QObject(&ribbon),
      ribbon_(ribbon),
      tabs_(std::move(tabs)),
      trade_(shell::TradeFrom(KeptTrade().toStdString())),
      level_(shell::LevelFrom(Settings().value(QLatin1String(LevelKey())).toString().toStdString())) {
    auto* menu = new QMenu(&button);
    menu->setToolTipsVisible(true);
    FillMenu(*menu);
    button.setMenu(menu);
    button.setPopupMode(QToolButton::InstantPopup);
    Apply();
}

RibbonPresetController* RibbonPresetController::Of(const QTabWidget& ribbon) {
    return ribbon.findChild<RibbonPresetController*>(Qt::FindDirectChildrenOnly);
}

void RibbonPresetController::FillMenu(QMenu& menu) {
    const auto add = [this, &menu](const QString& title, const std::vector<shell::PresetInfo>& infos, int current, const std::function<void(int)>& choose) {
        if (!menu.isEmpty()) {
            menu.addSeparator();
        }
        menu.addAction(title)->setEnabled(false); // The look of the ribbon shows no texts of sections.
        auto* group = new QActionGroup(&menu);
        for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
            const auto& info = infos[static_cast<std::size_t>(i)];
            auto* action = menu.addAction(tr(info.label));
            action->setToolTip(tr(info.purpose));
            action->setData(QString::fromLatin1(info.id)); // No object name, or it would be a command of its own.
            action->setCheckable(true);
            action->setChecked(i == current);
            group->addAction(action);
            connect(action, &QAction::triggered, this, [choose, i]() { choose(i); });
        }
    };
    add(tr("Workspace"), shell::Trades(), static_cast<int>(trade_), [this](int i) { Choose(static_cast<shell::Trade>(i), level_); });
    add(tr("Commands Shown"), shell::Levels(), static_cast<int>(level_), [this](int i) { Choose(trade_, static_cast<shell::Level>(i)); });
}

void RibbonPresetController::Choose(shell::Trade trade, shell::Level level) {
    trade_ = trade;
    level_ = level;
    const auto keep = [](const char* key, const shell::PresetInfo& info) { Settings().setValue(QLatin1String(key), QString::fromLatin1(info.id)); };
    keep(TradeKey(), shell::Trades()[static_cast<std::size_t>(trade)]);
    keep(LevelKey(), shell::Levels()[static_cast<std::size_t>(level)]);
    Apply();
    emit Changed();
}

std::string RibbonPresetController::PlaceOf(int tab, const QString& panel, const QString& command) const {
    std::string place = EnglishOf(ribbon_.tabText(tab));
    if (!panel.isEmpty()) {
        place += '/' + EnglishOf(panel);
    }
    if (!command.isEmpty()) {
        place += '/' + command.toStdString();
    }
    return place;
}

bool RibbonPresetController::ShowsTab(int tab) const {
    return std::find(tabs_.begin(), tabs_.end(), tab) == tabs_.end() || shell::ShowsPlace(trade_, level_, PlaceOf(tab));
}

QString RibbonPresetController::FirstPartTab() const {
    return DesktopWorkspace::tr(std::string(shell::FirstPartTab(trade_)).c_str());
}

void RibbonPresetController::Apply() {
    for (const int tab : tabs_) {
        if (auto* page = dynamic_cast<RibbonPage*>(ribbon_.widget(tab))) {
            page->Withhold([this, tab](const QString& panel, const QString& command) {
                return shell::ShowsPlace(trade_, level_, PlaceOf(tab, panel, command));
            });
        }
    }
    MoreOptions::SetFolding(level_ == shell::Level::Simple);
}

} // namespace spark3d::ui::desktop
