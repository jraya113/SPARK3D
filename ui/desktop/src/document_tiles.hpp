#pragma once

#include <QObject>
#include <QString>

#include <vector>

class QGridLayout;
class QToolButton;
class QWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

enum class WindowLayout { Single,
                          SideBySide,
                          Stacked };

/// Shows all open documents at once. Only one is worked on, and the others are pictures until they are clicked.
class DocumentTiles final : public QObject {
    Q_OBJECT

public:
    /// Makes the area between the docks, and in it the place for the document that is worked on. Belongs to the
    /// workspace.
    explicit DocumentTiles(DesktopWorkspace& workspace);

    /// The same layout once more shows one document again.
    void ArrangeWindows(WindowLayout wanted);
    void ShowDocumentWindows();
    /// Of the document that is worked on, if it has a title of its own now
    void SetTitle(const QString& title);

private:
    [[nodiscard]] QWidget* MakeWindowTitle(const QString& name, bool isShown, QToolButton* tab, QToolButton* close);

    DesktopWorkspace& workspace_;
    QWidget* documentArea_ = nullptr; // Everything between the docks
    QGridLayout* documentGrid_ = nullptr;
    WindowLayout windowLayout_ = WindowLayout::Single;
    std::vector<QWidget*> windowParts_;  // Titles and pictures while several documents are shown
    QToolButton* windowTitle_ = nullptr; // Of the document that is worked on
};

} // namespace spark3d::ui::desktop
