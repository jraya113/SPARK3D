#include "spark3d/ui/help/startup_screen.hpp"

#include "spark3d/ui/help/program.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
#include <QWindow>

#include <algorithm>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void LoadStartupPictures() {
    Q_INIT_RESOURCE(startup_pictures);
}

namespace spark3d::ui::help {

namespace {

constexpr QSize kSize(820, 480); // The pictures have twice as many pixels, for sharp screens.
constexpr int kTextLeft = 35;
constexpr int kVersionTop = 320;
constexpr int kTextWidth = 260;
constexpr int kTextHeight = 30;
constexpr int kLargestText = 17;

QPixmap ForScreen(const QString& name) {
    const QImage picture(name);
    if (picture.isNull()) {
        return {};
    }
    const QScreen* screen = QGuiApplication::primaryScreen();
    const qreal scale = screen ? screen->devicePixelRatio() : 1.0;
    QPixmap pixmap = QPixmap::fromImage(picture.scaled(kSize * scale, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    pixmap.setDevicePixelRatio(scale);
    return pixmap;
}

} // namespace

QStringList StartupPictures() {
    LoadStartupPictures();
    const QStringList names = CurrentProgram() == Program::SparkVault
                                  ? QStringList{"safe"}
                                  : QStringList{"turbo-wheel", "gearbox", "drone", "radial-engine", "rocket-engine"};
    QStringList pictures;
    for (const QString& name : names) {
        pictures << QStringLiteral(":/spark3d/ui/help/startup/%1.jpg").arg(name);
    }
    return pictures;
}

QString NextStartupPicture() {
    const QStringList pictures = StartupPictures();
    if (pictures.size() < 2) {
        return pictures.value(0);
    }
    // The file with the settings of the desktop, which the manual uses too
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop"));
    const QString key = QStringLiteral("startup/picture");
    const int next = settings.value(key, 0).toInt();
    const int index = next >= 0 && next < pictures.size() ? next : 0;
    settings.setValue(key, static_cast<int>((index + 1) % pictures.size()));
    return pictures[index];
}

StartupScreen::StartupScreen(const QString& picture, std::chrono::milliseconds shortest)
    : QSplashScreen(ForScreen(picture)), shortest_(shortest) {
    setAttribute(Qt::WA_QuitOnClose, false); // The program ends with its window, even if the picture is still there.
    setWindowTitle(ProgramName());
    setAccessibleName(tr("%1, version %2").arg(ProgramName(), QCoreApplication::applicationVersion()));
}

void StartupScreen::Appear() {
    if (pixmap().isNull()) {
        return;
    }
    qApp->installEventFilter(this); // From here on, a question during the start already makes it leave.
    show();
    // Some systems show a window only a moment later. Without the picture, the program starts just as well.
    constexpr qint64 kLongestWait = 200; // Milliseconds
    QElapsedTimer waiting;
    waiting.start();
    do {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    } while (!(windowHandle() && windowHandle()->isExposed()) && waiting.elapsed() < kLongestWait);
    repaint();
}

bool StartupScreen::event(QEvent* event) {
    // Here QSplashScreen waits for a window that the system only makes afterwards, which always costs a second.
    // NOLINTNEXTLINE(bugprone-parent-virtual-call)
    return event->type() == QEvent::Show ? QWidget::event(event) : QSplashScreen::event(event);
}

void StartupScreen::showEvent(QShowEvent* event) {
    QSplashScreen::showEvent(event);
    shown_.start();
}

void StartupScreen::drawContents(QPainter* painter) {
    const QString text = tr("Version %1").arg(QCoreApplication::applicationVersion());
    QFont font = QApplication::font();
    font.setWeight(QFont::DemiBold);
    font.setPixelSize(kLargestText);
    // Names of review versions can be long.
    if (const int width = QFontMetrics(font).horizontalAdvance(text); width > kTextWidth) {
        font.setPixelSize(std::max(1, kLargestText * kTextWidth / width));
    }
    painter->setFont(font);
    painter->setPen(Qt::white);
    painter->drawText(QRect(kTextLeft, kVersionTop, kTextWidth, kTextHeight), Qt::AlignLeft | Qt::AlignVCenter, text);
}

void StartupScreen::LeaveAfter(QWidget& window) {
    if (!isVisible()) {
        return;
    }
    window_ = &window;
    raise(); // The window has just been put in front of it.
    const auto left = shortest_ - std::chrono::milliseconds(shown_.isValid() ? shown_.elapsed() : 0);
    QTimer::singleShot(std::max(left, std::chrono::milliseconds(0)), this, &StartupScreen::Leave);
}

bool StartupScreen::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
    case QEvent::KeyPress:
    case QEvent::Wheel:
        Leave();
        break;
    case QEvent::Show: // A question, such as the one about work that was not saved, must not lie behind the picture.
        if (const auto* shown = qobject_cast<QWidget*>(watched); shown && shown != this && shown->windowType() == Qt::Dialog) {
            Leave();
        }
        break;
    case QEvent::Close:
        if (watched == window_) {
            Leave();
        }
        break;
    default:
        break;
    }
    return false;
}

void StartupScreen::Leave() {
    qApp->removeEventFilter(this);
    hide();
    setPixmap({}); // Not needed again
}

} // namespace spark3d::ui::help
