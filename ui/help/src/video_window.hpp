#pragma once

#include <QWidget>

class QLabel;
class QMovie;
class QProgressBar;
class QPushButton;

namespace spark3d::ui::help {

/// Plays one of the short videos of the manual. They have no sound, and are part of the program.
class VideoWindow : public QWidget {
    Q_OBJECT
public:
    /// `name` is the path of the video as the manual writes it, such as "videos/pdm-set-up.gif".
    explicit VideoWindow(const QString& name, QWidget* parent = nullptr);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void PlayOrPause();
    void ShowFrame();
    void ShowState();

    QMovie* movie_ = nullptr;
    QLabel* picture_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* play_ = nullptr;
};

} // namespace spark3d::ui::help
