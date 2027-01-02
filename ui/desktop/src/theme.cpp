#include "theme.hpp"

#include "settings.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QApplication>

#include <initializer_list>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kThemeSetting = "theme";
constexpr const char* kDark = "darkTheme"; // All that versions before the Blueprint theme know

ThemeName& Shown() {
    static ThemeName name = ThemeName::Light;
    return name;
}

QString Fields() {
    return QStringLiteral(R"(
        QAbstractSpinBox, QComboBox, QLineEdit {
            background: @field; color: @text; border: 1px solid @border; border-radius: 2px;
            padding: 2px 5px; min-height: 18px; selection-background-color: @accent;
            selection-color: @accentText;
        }
        QAbstractSpinBox:focus, QComboBox:focus, QLineEdit:focus { border-color: @accent; }
        QAbstractSpinBox:disabled, QComboBox:disabled, QLineEdit:disabled { color: @faintText; }
        QCheckBox::indicator, QAbstractItemView::indicator {
            width: 13px; height: 13px; background: @field; border: 1px solid @faintText; border-radius: 2px;
        }
        QCheckBox::indicator:hover, QAbstractItemView::indicator:hover { border-color: @accent; }
        QCheckBox::indicator:checked, QAbstractItemView::indicator:checked {
            background: @accent; border-color: @accent; image: url(@checkMark);
        }
        QCheckBox::indicator:disabled, QAbstractItemView::indicator:disabled { border-color: @border; }
        QCheckBox::indicator:checked:disabled { background: @border; }
        QToolTip { background: @field; color: @text; border: 1px solid @border; padding: 4px; }
        QScrollBar { background: @surface; border: none; }
        QScrollBar:vertical { width: 13px; }
        QScrollBar:horizontal { height: 13px; }
        QScrollBar::handle { background: @faintText; border: 3px solid @surface; border-radius: 6px; }
        QScrollBar::handle:vertical { min-height: 28px; }
        QScrollBar::handle:horizontal { min-width: 28px; }
        QScrollBar::handle:hover, QScrollBar::handle:pressed { background: @text; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: @surface; }
        QMenu { background: @field; color: @text; border: 1px solid @border; padding: 3px; }
        QMenu::item { padding: 5px 24px 5px 24px; }
        QMenu::item:selected { background: @hover; }
        QMenu::item:disabled { color: @faintText; }
        QMenu::separator { height: 1px; background: @border; margin: 3px 6px; }
    )");
}

} // namespace

QString Filled(QString style, const Theme& t) {
    style.replace(QLatin1String("@checkMark"), t.dark ? QLatin1String(":/spark3d/ui/icons/check-dark.png") : QLatin1String(":/spark3d/ui/icons/check-light.png"));
    // Longer names come first, so that @accentText is not read as @accent.
    const std::initializer_list<std::pair<const char*, QColor>> names{
        {"@titleBar", t.titleBar}, {"@tabRow", t.tabRow},   {"@surface", t.surface},
        {"@field", t.field},       {"@border", t.border},   {"@text", t.text},
        {"@faintText", t.faintText}, {"@hover", t.hover},   {"@pressed", t.pressed},
        {"@accentText", t.accentText}, {"@accent", t.accent}, {"@error", t.error},
        {"@staleBack", t.dark ? QColor(0x5a, 0x43, 0x12) : QColor(0xff, 0xe2, 0x9a)}, {"@staleLine", QColor(0xb8, 0x6e, 0x00)}};
    for (const auto& [name, color] : names) {
        style.replace(QLatin1String(name), color.name());
    }
    return style;
}

const Theme& LightTheme() {
    static const Theme kTheme{
        false,
        QColor(0xe3, 0xe6, 0xea), QColor(0xd6, 0xda, 0xe0), QColor(0xf5, 0xf5, 0xf5),
        QColor(0xff, 0xff, 0xff), QColor(0xbf, 0xc5, 0xcc), QColor(0x2b, 0x2f, 0x36),
        QColor(0x6b, 0x72, 0x7c), QColor(0xd4, 0xe7, 0xf7), QColor(0xb3, 0xd6, 0xf2),
        QColor(0x06, 0x74, 0xb8), QColor(0xff, 0xff, 0xff), QColor(0xb4, 0x23, 0x18),
        QColor(0xc3, 0xcd, 0xd9), QColor(0xf4, 0xf6, 0xf8),
        QColor(0x1e, 0x7e, 0x34),
        QColor(0x1a, 0x6f, 0xe8), QColor(0x1a, 0x6f, 0xe8), QColor(0x10, 0x14, 0x1a), QColor(0xa1, 0x62, 0x07), 2.0,
        QColor(0x26, 0x63, 0xeb), QColor(0xb4, 0xbb, 0xc4), QColor(196, 198, 202), QColor(250, 252, 255), QColor(214, 221, 230, 210)};
    return kTheme;
}

const Theme& DarkTheme() {
    static const Theme kTheme{
        true,
        QColor(0x22, 0x29, 0x33), QColor(0x2a, 0x32, 0x3e), QColor(0x3b, 0x44, 0x53),
        QColor(0x2e, 0x36, 0x42), QColor(0x55, 0x60, 0x70), QColor(0xf0, 0xf2, 0xf5),
        QColor(0xa9, 0xb2, 0xbe), QColor(0x4c, 0x5a, 0x6e), QColor(0x33, 0x5f, 0x86),
        QColor(0x38, 0xab, 0xdf), QColor(0x10, 0x1a, 0x24), QColor(0xff, 0x9b, 0x8f),
        QColor(0x2b, 0x35, 0x43), QColor(0x5a, 0x68, 0x7a),
        QColor(0x6f, 0xd6, 0x86),
        QColor(0x4d, 0xa6, 0xff), QColor(0x4d, 0xa6, 0xff), QColor(0xff, 0xff, 0xff), QColor(0xe0, 0xb0, 0x50), 2.0,
        QColor(0x26, 0x63, 0xeb), QColor(0x2b, 0x2f, 0x36), QColor(150, 152, 156), QColor(205, 207, 211), QColor(96, 106, 120, 190),
        LightTheme().drawnInModel, LightTheme().chosenDatum,
        LightTheme().axisX, LightTheme().axisY, LightTheme().axisZ, LightTheme().cornerZ, QColor(0xc8, 0x55, 0x55), QColor(0x46, 0xa8, 0x62)};
    return kTheme;
}

const Theme& BlueprintTheme() {
    // Every line of a sketch is white, as on a blueprint. Those that can still move are thinner, with blue ends.
    static const Theme kTheme{
        true,
        QColor(0x07, 0x1a, 0x38), QColor(0x0a, 0x22, 0x47), QColor(0x12, 0x32, 0x62),
        QColor(0x0c, 0x26, 0x4e), QColor(0x3a, 0x5f, 0x96), QColor(0xf2, 0xf7, 0xff),
        QColor(0xa9, 0xc3, 0xe6), QColor(0x1e, 0x4a, 0x86), QColor(0x2a, 0x5f, 0xa6),
        QColor(0x7c, 0xc0, 0xf5), QColor(0x07, 0x1a, 0x38), QColor(0xff, 0xa7, 0x9b),
        QColor(0x18, 0x41, 0x7e), QColor(0x18, 0x41, 0x7e),
        QColor(0x9f, 0xd8, 0xff),
        QColor(0xff, 0xff, 0xff), QColor(0x7c, 0xc8, 0xff), QColor(0xff, 0xff, 0xff), QColor(0xa8, 0xd0, 0xff), 1.2,
        QColor(0xff, 0xff, 0xff), QColor(0x0b, 0x25, 0x4c), QColor(112, 148, 200), QColor(186, 212, 246), QColor(54, 98, 164, 190),
        QColor(0x8f, 0xd0, 0xff), QColor(0x5f, 0xe0, 0xff),
        QColor(0xff, 0x6b, 0x6b), QColor(0x5f, 0xe0, 0x8a), QColor(0x8f, 0xd0, 0xff), QColor(0x8f, 0xd0, 0xff),
        QColor(0xff, 0x7a, 0x7a), QColor(0x5f, 0xe0, 0x8a)};
    return kTheme;
}

const Theme& CurrentTheme() {
    switch (Shown()) {
    case ThemeName::Dark: return DarkTheme();
    case ThemeName::Blueprint: return BlueprintTheme();
    default: return LightTheme();
    }
}

void SetCurrentTheme(ThemeName name) {
    Shown() = name;
}

void UseTheme(ThemeName name) {
    SetCurrentTheme(name);
    icons::SetDesktopIconTheme(name == ThemeName::Blueprint ? icons::IconTheme::DesktopBlueprint
                               : name == ThemeName::Dark    ? icons::IconTheme::DesktopDark
                                                            : icons::IconTheme::DesktopLight);
    QApplication::setPalette(PaletteOf(CurrentTheme()));
}

ThemeName RememberedTheme() {
    const auto settings = Settings();
    const bool isDark = settings.value(QLatin1String(kDark), false).toBool();
    // An older version on the same computer may have gone back to light since.
    return !isDark                                                                                 ? ThemeName::Light
           : settings.value(QLatin1String(kThemeSetting)).toString() == QLatin1String("blueprint") ? ThemeName::Blueprint
                                                                                                   : ThemeName::Dark;
}

void RememberTheme(ThemeName name) {
    auto settings = Settings();
    settings.setValue(QLatin1String(kDark), name != ThemeName::Light);
    settings.setValue(QLatin1String(kThemeSetting), name == ThemeName::Blueprint ? QLatin1String("blueprint")
                                                    : name == ThemeName::Dark    ? QLatin1String("dark")
                                                                                 : QLatin1String("light"));
}

QPalette PaletteOf(const Theme& t) {
    QPalette palette;
    palette.setColor(QPalette::Window, t.surface);
    palette.setColor(QPalette::WindowText, t.text);
    palette.setColor(QPalette::Base, t.field);
    palette.setColor(QPalette::AlternateBase, t.surface);
    palette.setColor(QPalette::Text, t.text);
    palette.setColor(QPalette::PlaceholderText, t.faintText);
    palette.setColor(QPalette::Button, t.surface);
    palette.setColor(QPalette::ButtonText, t.text);
    palette.setColor(QPalette::ToolTipBase, t.field);
    palette.setColor(QPalette::ToolTipText, t.text);
    palette.setColor(QPalette::Highlight, t.accent);
    palette.setColor(QPalette::HighlightedText, t.accentText);
    palette.setColor(QPalette::Link, t.accent);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, t.faintText);
    }
    return palette;
}

QString WorkspaceStyle(const Theme& theme) {
    return Filled(Fields() + QStringLiteral(R"(
        QMainWindow { background: @tabRow; color: @text; }
        QMainWindow::separator { background: @border; width: 3px; height: 3px; }
        QLabel { color: @text; background: transparent; }
        QPushButton {
            color: @text; background: @field; border: 1px solid @border; border-radius: 2px;
            padding: 4px 12px;
        }
        QPushButton:hover { background: @hover; border-color: @accent; }
        QPushButton:disabled { color: @faintText; }

        QToolBar#InventorQAT {
            background: @titleBar; border: none; border-bottom: 1px solid @border;
            padding: 2px 6px; spacing: 1px;
        }
        QToolBar#InventorQAT QToolButton {
            color: @text; background: transparent; border: 1px solid transparent;
            border-radius: 2px; padding: 3px;
        }
        QToolBar#InventorQAT QToolButton:hover { background: @hover; border-color: @accent; }
        QToolBar#InventorQAT QToolButton:pressed { background: @pressed; }
        QToolBar#InventorQAT::separator { background: @border; width: 1px; margin: 4px 4px; }
        QLabel#appBadge { margin-left: 2px; margin-right: 6px; }
        QLabel#documentTitle { color: @text; font-size: 12px; }

        QToolBar#ribbonBar { background: @tabRow; border: none; padding: 0; spacing: 0; }
        QTabWidget#InventorRibbon::pane { background: @surface; border: none; border-bottom: 1px solid @border; }
        QTabWidget#InventorRibbon::tab-bar { left: 0; }
        QTabWidget#InventorRibbon QTabBar { background: @tabRow; }
        QTabWidget#InventorRibbon QTabBar::tab {
            background: transparent; color: @text; padding: 5px 13px; border: none; font-size: 12px;
        }
        QTabWidget#InventorRibbon QTabBar::tab:hover { background: @hover; }
        QTabWidget#InventorRibbon QTabBar::tab:selected { background: @surface; border-top: 2px solid @accent; }
        QTabWidget#InventorRibbon QTabBar::tab:disabled { color: @faintText; }
        QToolButton#fileButton {
            background: @accent; color: @accentText; font-weight: 600; font-size: 12px;
            border: none; padding: 5px 16px;
        }
        QToolButton#fileButton::menu-indicator { image: none; }
        QWidget#ribbonPage, QFrame#ribbonPopup { background: @surface; }
        QFrame#ribbonPopup { border: 1px solid @border; }
        QFrame#ribbonDivider { background: @border; border: none; }
        QLabel#ribbonCaption { color: @faintText; font-size: 10px; }
        QWidget#ribbonPanel QToolButton {
            background: transparent; border: 1px solid transparent; border-radius: 2px;
            padding: 2px 4px; color: @text; font-size: 11px;
        }
        QWidget#ribbonPanel QToolButton:hover { background: @hover; border-color: @accent; }
        QWidget#ribbonPanel QToolButton:pressed, QWidget#ribbonPanel QToolButton:checked {
            background: @pressed; border-color: @accent;
        }
        QWidget#ribbonPanel QToolButton:disabled { color: @faintText; }

        QWidget#panelColumn { background: @surface; }
        QWidget#panelColumn QLabel { color: @faintText; font-size: 12px; }
        QDockWidget { color: @text; font-size: 12px; }
        QDockWidget::title { background: @tabRow; color: @text; padding: 5px 8px; }
        QWidget#browserPane { background: @surface; }
        QWidget#rocketPane, QScrollArea#rocketScroll, QWidget#rocketContent { background: @surface; }
        QWidget#rocketPane QLabel { font-size: 12px; }
        QWidget#rocketPane QPushButton {
            color: @text; background: @field; border: 1px solid @border; border-radius: 2px;
            padding: 4px 10px; font-size: 12px;
        }
        QWidget#rocketPane QPushButton:hover { background: @hover; border-color: @accent; }
        QTreeWidget { background: @surface; color: @text; border: none; font-size: 12px; outline: none; }
        QTreeWidget::item { padding: 1px 0; }
        QTreeWidget::item:hover { background: @hover; }
        QTreeWidget::item:selected { background: @pressed; color: @text; }
        QTreeWidget:disabled, QTreeWidget::item:disabled { color: @faintText; }
        QHeaderView::section { background: @surface; color: @text; border: none; padding: 3px; }

        QToolBar#documentBar {
            background: @tabRow; border: none; border-top: 1px solid @border; padding: 0 4px; spacing: 1px;
        }
        QToolBar#documentTabs, QScrollArea#documentTabStrip { background: @tabRow; border: none; padding: 0; spacing: 1px; }
        QToolBar#documentBar QToolButton {
            color: @text; background: transparent; border: none; padding: 4px 14px; font-size: 11px;
        }
        QToolBar#documentBar QToolButton[closable="true"] { padding-right: 30px; }
        QToolBar#documentBar QToolButton:hover { background: @hover; }
        QToolBar#documentBar QToolButton:checked { background: @surface; border-bottom: 2px solid @accent; }
        QToolBar#documentBar QToolButton[stale="true"] { background: @staleBack; }
        QToolBar#documentBar QToolButton[stale="true"]:hover, QToolBar#documentBar QToolButton[stale="true"]:checked {
            background: @staleBack; border-bottom: 2px solid @staleLine;
        }
        QToolBar#documentBar QToolButton#closeDocumentTab {
            padding: 0; border-radius: 3px; color: @faintText; font-size: 13px;
        }
        QToolBar#documentBar QToolButton#closeDocumentTab:hover { background: @border; color: @text; }
        QWidget#documentArea { background: @border; }
        QWidget#windowTitle, QWidget#shownWindowTitle { background: @tabRow; }
        QWidget#shownWindowTitle { background: @surface; border-top: 2px solid @accent; }
        QWidget#windowTitle { border-top: 2px solid @tabRow; }
        QToolButton#windowName, QToolButton#closeWindow {
            color: @text; background: transparent; border: none; padding: 3px 6px; font-size: 11px; text-align: left;
        }
        QToolButton#windowName:hover, QToolButton#closeWindow:hover { background: @hover; }
        QStatusBar { background: @titleBar; color: @text; border-top: 1px solid @border; font-size: 11px; }
        QStatusBar::item { border: none; }
        QStatusBar QLabel { padding: 0 8px; font-size: 11px; }

        QWidget#navigationBar { background: @surface; border: 1px solid @border; border-radius: 4px; }
        QWidget#navigationBar QToolButton {
            background: transparent; border: 1px solid transparent; border-radius: 2px; padding: 3px;
        }
        QWidget#navigationBar QToolButton:hover { background: @hover; border-color: @accent; }
        QWidget#navigationBar QToolButton:checked { background: @pressed; border-color: @accent; }
        QToolButton#relationMark { background: @surface; border: 1px solid @border; border-radius: 4px; }
        QToolButton#relationMark:hover { background: @hover; border-color: @accent; }
        QToolButton#relationMark[broken="true"] { border: 2px solid #d83a34; }
        QFrame#miniToolbar, QFrame#sectionToolbar, QFrame#assembleBox { background: @surface; border: 1px solid @border; border-radius: 4px; }
        QFrame#miniToolbar QToolButton, QFrame#sectionToolbar QToolButton, QFrame#assembleBox QToolButton {
            background: transparent; border: 1px solid transparent; border-radius: 3px; padding: 4px;
        }
        QFrame#sectionToolbar QToolButton:checked, QFrame#assembleBox QToolButton:checked { background: @pressed; border-color: @accent; }
        QFrame#miniToolbar QToolButton:hover, QFrame#sectionToolbar QToolButton:hover, QFrame#assembleBox QToolButton:hover { background: @hover; border-color: @accent; }
        QLabel#pickHint {
            background: @surface; color: @text; border: 1px solid @border; border-radius: 3px; padding: 3px 7px; font-size: 11px;
        }
        QDoubleSpinBox#handleValue {
            background: @field; color: @text; border: 1px solid @accent; border-radius: 3px; padding: 2px 6px; font-size: 12px;
        }
        QLabel#planeHint, QLabel#boardNotice {
            background: @surface; border: 1px solid @accent; border-radius: 4px; padding: 6px 12px;
        }
        QLabel#errorLabel {
            background: @surface; color: @error; border: 1px solid @error; border-left: 4px solid @error;
            border-radius: 3px; padding: 7px 12px; font-size: 12px;
        }

        QWidget#homePage, QWidget#pdmPage { background: @surface; }
        QLabel#homeHeading { font-size: 15px; font-weight: 600; }
        QWidget#homePage QToolButton {
            background: @field; color: @text; border: 1px solid @border; border-radius: 3px;
            padding: 12px; font-size: 12px;
        }
        QWidget#homePage QToolButton:hover { background: @hover; border-color: @accent; }
        QWidget#pdmPage QTreeWidget { background: @field; border: 1px solid @border; }
        QWidget#homePage QListWidget { background: @field; color: @text; border: 1px solid @border; font-size: 12px; }
        QWidget#homePage QListWidget::item { padding: 6px; }
        QWidget#homePage QListWidget::item:hover { background: @hover; }
    )"), theme);
}

QString PanelStyle(const Theme& theme) {
    return Filled(Fields() + QStringLiteral(R"(
        QDialog#commandPanel { background: @surface; border: 1px solid @border; }
        QLabel { color: @text; background: transparent; font-size: 12px; }
        QWidget#panelHeader { background: @tabRow; }
        QScrollArea#panelScroll, QWidget#panelInputs { background: transparent; }
        QLabel#panelTitle { font-weight: 600; }
        QToolButton { color: @text; background: transparent; border: none; padding: 3px; }
        QToolButton:hover { background: @hover; }
        QToolButton#panelClose, QToolButton#panelPlace { font-size: 16px; padding: 0 4px; }
        QToolButton#panelPlace::menu-indicator { image: none; }
        QLineEdit, QComboBox, QComboBox QAbstractItemView, QAbstractSpinBox { font-size: 12px; }
        QToolButton#panelSection {
            background: @tabRow; font-weight: 600; font-size: 11px; padding: 4px 6px; text-align: left;
        }
        QLabel#pick { background: @field; border: 1px solid @border; border-radius: 2px; padding: 3px 6px; }
        QLabel#pick[missing="true"] { border-color: @accent; color: @accent; }
        QToolButton[pickField="true"] {
            background: @field; border: 1px solid @border; border-radius: 2px; padding: 3px 6px;
            font-size: 12px; text-align: left;
        }
        QToolButton[pickField="true"]:checked { border-color: @accent; }
        QToolButton[pickField="true"][missing="true"] { color: @accent; }
        QToolButton[choiceIcon="true"] { border: 1px solid transparent; border-radius: 3px; padding: 3px; }
        QToolButton[choiceIcon="true"]:hover { border-color: @accent; }
        QToolButton[choiceIcon="true"]:checked { background: @pressed; border-color: @accent; }
        QWidget#presetRow { background: transparent; }
        QLabel#chatQuestion { background: @pressed; color: @text; border-radius: 6px; padding: 6px; margin-top: 6px; }
        QLabel#chatNote, QLabel#chatTool { color: @faintText; }
        QLabel#chatProblem, QLabel#studyAnswer[bad="true"] { color: @error; }
        QLabel#panelMessage { color: @error; padding: 0 10px 8px 10px; }
        QLabel#panelMessage[hint="true"] { color: @text; }
        QCheckBox { color: @text; font-size: 12px; spacing: 6px; }
        QListWidget { color: @text; background: @field; border: 1px solid @border; border-radius: 2px; font-size: 12px; }
        QListWidget::item:selected { background: @hover; color: @text; }
        QPushButton {
            color: @text; background: @field; border: 1px solid @border; border-radius: 2px;
            padding: 4px 16px; font-size: 12px;
        }
        QPushButton:hover { background: @hover; border-color: @accent; }
        QPushButton#okButton { background: @accent; color: @accentText; border-color: @accent; }
        QPushButton:disabled, QPushButton#okButton:disabled {
            background: @surface; color: @faintText; border-color: @border;
        }
    )"),
                  theme);
}

QString TouchPanelStyle() {
    return QStringLiteral(R"(
        QAbstractSpinBox, QComboBox, QLineEdit { min-height: 32px; font-size: 14px; }
        QComboBox QAbstractItemView::item { min-height: 36px; }
        QLabel, QCheckBox { font-size: 13px; }
        QCheckBox { min-height: 34px; }
        QCheckBox::indicator, QAbstractItemView::indicator { width: 20px; height: 20px; }
        QListWidget { font-size: 13px; }
        QListWidget::item { min-height: 34px; }
        QToolButton { min-width: 26px; min-height: 26px; }
        QToolButton#panelSection { min-height: 26px; font-size: 12px; }
        QToolButton[pickField="true"] { min-height: 30px; font-size: 13px; }
        QPushButton { min-height: 30px; font-size: 13px; }
        QPushButton[touchKey="true"] { min-height: 34px; padding: 0; font-size: 16px; }
    )");
}

} // namespace spark3d::ui::desktop
