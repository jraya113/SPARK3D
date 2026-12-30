#pragma once

#include <QString>
#include <QStringList>
#include <QToolButton>
#include <QWidget>

#include <functional>
#include <utility>
#include <vector>

class QAction;
class QHBoxLayout;
class QMenu;

namespace spark3d::ui::desktop {

struct RibbonItem {
    QString name; // Object name, so that tests and shortcuts can find the button
    QString text;
    QString icon;
    std::function<void()> onClick;
    QString tip; // What the command does. The name and the shortcut are added to it.
    QString command{}; // In the command registry, when the button has another name
};

struct RibbonGroup {
    QString caption;
    std::vector<QWidget*> items;
    bool foldsLast = false; // Stays open while other panels can fold instead
};

/// Gives the button an icon that follows the theme.
void SetThemedIcon(QToolButton* button, const QString& icon, int size);
void SetThemedIcon(QAction* action, const QString& icon);
/// Draws the icons of all buttons and menu entries below `root` again, for example after a change of theme.
void RefreshThemedIcons(QWidget* root);

[[nodiscard]] QToolButton* MakeLargeButton(QWidget* parent, const QString& text, const QString& icon);
[[nodiscard]] QToolButton* MakeLargeButton(QWidget* parent, const RibbonItem& item);

/// Up to three small buttons under each other, with their names unless `iconsOnly`.
[[nodiscard]] QWidget* MakeSmallButtons(QWidget* parent, const std::vector<RibbonItem>& items, bool iconsOnly = false);

/// A large button for several commands. Its picture runs the one that was used last, and the name
/// below opens the list. It has the object name of the command that it runs.
class DropButton final : public QToolButton {
public:
    /// An item without a name starts a section of the list with its text.
    DropButton(QWidget* parent, const QString& text, const std::vector<RibbonItem>& items);

    /// Makes this command the one that the picture runs. False when the list does not have it.
    bool Show(const QString& name);
    /// The object names of all commands in the list.
    [[nodiscard]] QStringList Names() const;

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    std::vector<RibbonItem> items_;
    std::size_t current_ = 0;
    QMenu* list_ = nullptr;
};

/// One tab of the ribbon. Panels that do not fit fold into a single button, from the right.
/// Those marked as foldsLast do so after all others.
class RibbonPage final : public QWidget {
public:
    RibbonPage(QWidget* parent, const std::vector<RibbonGroup>& groups);

    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] int FoldedPanels() const;
    /// The panel after all others that the user has filled. One without buttons takes it away.
    void SetOwnPanel(const RibbonGroup& group);
    /// Replaces the panels after the first `kept` ones, also the one that the user has filled.
    void SetPanels(const std::vector<RibbonGroup>& groups, std::size_t kept = 0);
    /// Before SetOwnPanel is called for the first time.
    void AddLastPanel(const RibbonGroup& group) { AddPanel(group); }
    /// Asked before a button of this tab runs its command. False stops it.
    void SetGuard(std::function<bool()> mayRun) { mayRun_ = std::move(mayRun); }
    /// Hides the panels and buttons that `shows` turns down. It is asked for each panel by its caption,
    /// then for the buttons by their object names. The panel that the user has filled always stays.
    void Withhold(const std::function<bool(const QString& panel, const QString& command)>& shows);

    /// Puts a control of this page in its final place at once, so that a list can open beside it. When its panel is
    /// folded, this opens the panel and returns the window of it, which the caller hides again.
    QWidget* Uncover(const QWidget& control);
    [[nodiscard]] bool MayRun() const { return !mayRun_ || mayRun_(); }

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;

private:
    struct Panel {
        QWidget* slot = nullptr;    // Place in the row, always visible
        QWidget* content = nullptr; // The panel itself, in the slot or in the popup
        QToolButton* folded = nullptr;
        QWidget* popup = nullptr;
        bool isFolded = false;
        bool foldsLast = false;
        QString caption;
        bool isWithheld = false;
    };
    void AddPanel(const RibbonGroup& group);
    void RemoveLastPanel();
    void Fit();
    void Fold(Panel& panel, bool fold);
    void OpenPopup(Panel& panel);

    QHBoxLayout* row_ = nullptr;
    std::vector<Panel> panels_;
    std::function<bool()> mayRun_;
    bool hasOwnPanel_ = false; // The last one
};

[[nodiscard]] QWidget* MakeRibbonTab(QWidget* parent, const std::vector<RibbonGroup>& groups);

} // namespace spark3d::ui::desktop
