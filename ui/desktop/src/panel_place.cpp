#include "panel_place.hpp"

#include "settings.hpp"

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QDockWidget>
#include <QGuiApplication>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kColumnWidth = 290;

struct PlaceName {
    PanelPlace place;
    const char* key; // In the settings, and for the tests
    const char* text;
};

constexpr std::array kPlaces{
    PlaceName{PanelPlace::OverModel, "model", QT_TRANSLATE_NOOP("PanelPlace", "Over the 3D View")},
    PlaceName{PanelPlace::Left, "left", QT_TRANSLATE_NOOP("PanelPlace", "Dock on the Left")},
    PlaceName{PanelPlace::Right, "right", QT_TRANSLATE_NOOP("PanelPlace", "Dock on the Right")},
    PlaceName{PanelPlace::Window, "window", QT_TRANSLATE_NOOP("PanelPlace", "Separate Window")},
};

QString PlaceKey() {
    return QStringLiteral("panel/place");
}

QString PositionKey() {
    return QStringLiteral("panel/position");
}

QDockWidget* DockOf(const QMainWindow& window) {
    return window.findChild<QDockWidget*>(QStringLiteral("panelDock"), Qt::FindDirectChildrenOnly);
}

QDockWidget* MakeDock(QMainWindow& window) {
    auto* dock = new QDockWidget(&window);
    dock->setObjectName(QStringLiteral("panelDock"));
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    dock->setTitleBarWidget(new QWidget(dock)); // The panel has a header of its own.
    auto* column = new QWidget(dock);
    column->setObjectName(QStringLiteral("panelColumn"));
    column->setMinimumWidth(kColumnWidth);
    auto* rows = new QVBoxLayout(column);
    auto* hint = new QLabel(QCoreApplication::translate("PanelPlace", "The panels of the commands open here."), column);
    hint->setWordWrap(true);
    rows->addWidget(hint);
    auto* change = new QToolButton(column);
    change->setObjectName(QStringLiteral("panelColumnPlace"));
    change->setText(QCoreApplication::translate("PanelPlace", "Open Them Elsewhere"));
    change->setPopupMode(QToolButton::InstantPopup);
    change->setMenu(MakePanelPlaceMenu(change, [&window](PanelPlace) { ShowPanelColumn(window, true); }));
    rows->addWidget(change);
    rows->addStretch(1);
    dock->setWidget(column);
    return dock;
}

} // namespace

PanelPlace SavedPanelPlace() {
    const QString saved = Settings().value(PlaceKey()).toString();
    for (const auto& each : kPlaces) {
        if (saved == QLatin1String(each.key)) {
            return each.place;
        }
    }
    return PanelPlace::OverModel;
}

void SavePanelPlace(PanelPlace place) {
    for (const auto& each : kPlaces) {
        if (each.place == place) {
            Settings().setValue(PlaceKey(), QString::fromLatin1(each.key));
        }
    }
}

std::optional<QPoint> SavedPanelPosition() {
    const QVariant saved = Settings().value(PositionKey());
    if (!saved.isValid()) {
        return std::nullopt;
    }
    // The monitor may be gone since then. The header must stay within reach.
    const QPoint position = saved.toPoint();
    return QGuiApplication::screenAt(position + QPoint(60, 12)) ? std::optional(position) : std::nullopt;
}

void SavePanelPosition(const QPoint& position) {
    Settings().setValue(PositionKey(), position);
}

void ShowPanelColumn(QMainWindow& window, bool room) {
    const auto place = SavedPanelPlace();
    const bool docked = place == PanelPlace::Left || place == PanelPlace::Right;
    auto* dock = DockOf(window);
    if (!docked || !room) {
        if (dock) {
            dock->hide();
        }
        return;
    }
    if (!dock) {
        dock = MakeDock(window);
    }
    const auto side = place == PanelPlace::Left ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea;
    if (window.dockWidgetArea(dock) != side) {
        window.addDockWidget(side, dock, Qt::Horizontal); // Beside the browser, not below it
    }
    dock->show();
}

QWidget* PanelColumn(const QMainWindow& window) {
    const auto* dock = DockOf(window);
    return dock && !dock->isHidden() ? dock->widget() : nullptr;
}

QMenu* MakePanelPlaceMenu(QWidget* parent, std::function<void(PanelPlace)> choose) {
    auto* menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("panelPlaceMenu"));
    auto* group = new QActionGroup(menu);
    for (const auto& each : kPlaces) {
        auto* action = menu->addAction(QCoreApplication::translate("PanelPlace", each.text));
        action->setObjectName(QStringLiteral("panelPlace.") + QLatin1String(each.key));
        action->setCheckable(true);
        group->addAction(action);
        QObject::connect(menu, &QMenu::aboutToShow, action, [action, place = each.place]() { action->setChecked(SavedPanelPlace() == place); });
        QObject::connect(action, &QAction::triggered, menu, [choose, place = each.place]() {
            SavePanelPlace(place);
            choose(place);
        });
    }
    return menu;
}

} // namespace spark3d::ui::desktop
