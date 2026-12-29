#pragma once

#include <QObject>

#include <functional>
#include <vector>

class QTabWidget;
class QToolButton;

namespace spark3d::ui::desktop {

/// The Flat Pattern tab of the ribbon. It is there only while a sheet lies flat in the 3D view.
/// Its buttons work on that sheet, and leave the panel of the flat pattern open.
class FlatPatternTab final : public QObject {
    Q_OBJECT

public:
    struct Actions {
        std::function<void()> saveBends;
        std::function<void()> check;
        std::function<void()> saveDxf;
        std::function<void()> foldBack;
    };

    explicit FlatPatternTab(QTabWidget& ribbon);
    /// The one of this ribbon.
    [[nodiscard]] static FlatPatternTab* Of(const QTabWidget& ribbon);

    /// Shows the tab until Close is called. `hasBends` tells whether there is a table to save.
    void Open(Actions actions, bool hasBends);
    /// Goes back to the tab that was open before, unless the user has chosen another one.
    void Close();
    [[nodiscard]] bool IsOpen() const { return isOpen_; }
    [[nodiscard]] int Index() const { return index_; }

private:
    void Enable(bool on, bool hasBends);

    QTabWidget& ribbon_;
    Actions actions_;
    std::vector<QToolButton*> buttons_;
    QToolButton* bends_ = nullptr;
    int index_ = -1;
    int before_ = -1;
    bool isOpen_ = false;
};

} // namespace spark3d::ui::desktop
