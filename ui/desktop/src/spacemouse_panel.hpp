#pragma once

#include <QCoreApplication>
#include <QDialog>
#include <QString>

class QHBoxLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace spark3d::ui::desktop {

[[nodiscard]] inline QString SpaceMouseText(const char* text) {
    return QCoreApplication::translate("SpaceMouse", text);
}

/// The frame of all windows for the 3D mouse, laid out like the settings of 3Dconnexion: the name
/// of the program over a colored line, the content, and a row of buttons that ends with Close.
class SpaceMousePanel : public QDialog {
public:
    /// `caption` is the small line over the name of the program, and may be empty.
    SpaceMousePanel(const QString& title, const QString& caption, QWidget* parent);

    [[nodiscard]] QVBoxLayout& Body() noexcept { return *body_; }
    /// Adds a button to the left of Close.
    QPushButton* AddButton(const QString& text);
    /// Adds the title of a group with a thin line under it.
    static QLabel* AddHeading(QVBoxLayout& layout, const QString& text, QWidget* parent);

private:
    QVBoxLayout* body_ = nullptr;
    QHBoxLayout* buttons_ = nullptr;
};

} // namespace spark3d::ui::desktop
