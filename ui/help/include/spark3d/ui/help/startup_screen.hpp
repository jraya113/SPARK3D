#pragma once

#include <QElapsedTimer>
#include <QPointer>
#include <QSplashScreen>
#include <QStringList>

#include <chrono>

namespace spark3d::ui::help {

/// The pictures of the running program, as names of resources.
[[nodiscard]] QStringList StartupPictures();
/// Another one at each call, in turn, also when the program was closed in between.
[[nodiscard]] QString NextStartupPicture();

/// The picture with the logo and the version of the running program that shows while it starts. Only the
/// programs for computers have one: on phones and tablets, the system shows a picture of its own.
class StartupScreen final : public QSplashScreen {
    Q_OBJECT

public:
    /// How long people have to see the picture when the program starts faster than that.
    static constexpr std::chrono::milliseconds kShortest{2000};

    explicit StartupScreen(const QString& picture, std::chrono::milliseconds shortest = kShortest);

    /// Shows the picture, and returns once it is on the screen.
    void Appear();

    /// The window of the program is there, and can be used already. The picture stays in front of it until
    /// its time is over. It goes at once when the user clicks or types, or when a dialog opens.
    void LeaveAfter(QWidget& window);

protected:
    void drawContents(QPainter* painter) override;
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Leave();

    std::chrono::milliseconds shortest_;
    QElapsedTimer shown_;
    QPointer<QWidget> window_;
};

} // namespace spark3d::ui::help
