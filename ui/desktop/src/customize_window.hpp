#pragma once

#include "command_catalog.hpp"

#include <QDialog>
#include <QLineEdit>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QToolButton;

namespace spark3d::ui::desktop {

/// Takes keys as they are pressed: letters one after the other, or one combination.
class KeyEdit final : public QLineEdit {
    Q_OBJECT

public:
    using QLineEdit::QLineEdit;

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
};

/// The commands around the pointer in one right-click menu, as SPARK3D comes.
struct MenuSituation {
    QString id;
    QString label;
    std::array<QString, 8> standard;
};

/// Own keys, an own panel in the ribbon and own right-click menus. Every change counts at once.
class CustomizeWindow final : public QDialog {
    Q_OBJECT

public:
    CustomizeWindow(const CommandCatalog& catalog, const QStringList& tabs, const std::vector<MenuSituation>& situations, QWidget* parent);

    [[nodiscard]] const Customization& Changes() const noexcept { return catalog_.Changes(); }

signals:
    void Changed();

private:
    /// A list of all commands with a choice of the tab and a search.
    struct Chooser {
        QComboBox* group = nullptr;
        QLineEdit* search = nullptr;
        QListWidget* list = nullptr;
    };
    [[nodiscard]] QWidget* MakeRibbonPage(const QStringList& tabs);
    [[nodiscard]] QWidget* MakeKeyPage();
    [[nodiscard]] QWidget* MakeMenuPage();
    [[nodiscard]] QWidget* MakeChooser(Chooser& chooser, const QString& name);
    void FillChooser(const Chooser& chooser) const;
    void FillGroups(QComboBox& box) const;
    void FillRibbon(int current);
    void FillKeys();
    void ShowKeys();
    void AssignKeys(const QString& keys);
    void ShowMenu();
    void SetMenuCommand(const QString& id);
    void Change(const Customization& changes);
    void Import();
    void Export();
    void ShowAll();
    [[nodiscard]] QString ChosenKeyCommand() const;
    [[nodiscard]] const MenuSituation& CurrentSituation() const;
    [[nodiscard]] std::array<QString, 8> CurrentMenu() const;

    CommandCatalog catalog_;
    std::vector<MenuSituation> situations_;

    Chooser ribbonCommands_;
    QListWidget* own_ = nullptr;
    QComboBox* ownTab_ = nullptr;

    QComboBox* keyGroup_ = nullptr;
    QComboBox* keyFilter_ = nullptr;
    QLineEdit* keySearch_ = nullptr;
    QTableWidget* keyTable_ = nullptr;
    KeyEdit* keyEdit_ = nullptr;
    QLabel* keyNote_ = nullptr;
    QPushButton* assign_ = nullptr;

    Chooser menuCommands_;
    QComboBox* situation_ = nullptr;
    std::array<QToolButton*, 8> places_{};
    int place_ = 0;
};

} // namespace spark3d::ui::desktop
