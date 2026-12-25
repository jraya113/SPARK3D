#include "video_window.hpp"

#include "spark3d/ui/icons/icon_library.hpp"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMovie>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::help {

VideoWindow::VideoWindow(const QString& name, QWidget* parent) : QWidget(parent, Qt::Window) {
    setObjectName(QStringLiteral("manualVideo"));
    setWindowTitle(tr("Video"));
    setWindowIcon(icons::MakeIcon(QStringLiteral("help"), icons::IconTheme::DesktopLight));
    setAttribute(Qt::WA_QuitOnClose, false); // Closing the main window ends the program.
    setAttribute(Qt::WA_DeleteOnClose);

    movie_ = new QMovie(QStringLiteral(":/spark3d/ui/help/") + name, {}, this);
    picture_ = new QLabel(this);
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setMinimumSize(320, 192);
    picture_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    play_ = new QPushButton(this);
    play_->setObjectName(QStringLiteral("playVideo"));
    auto* again = new QPushButton(tr("From the Start"), this);
    again->setObjectName(QStringLiteral("restartVideo"));
    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(8);

    auto* column = new QVBoxLayout(this);
    column->addWidget(picture_, 1);
    auto* row = new QHBoxLayout;
    row->addWidget(play_);
    row->addWidget(again);
    row->addWidget(progress_, 1);
    column->addLayout(row);

    connect(movie_, &QMovie::frameChanged, this, &VideoWindow::ShowFrame);
    connect(movie_, &QMovie::stateChanged, this, &VideoWindow::ShowState);
    connect(play_, &QPushButton::clicked, this, &VideoWindow::PlayOrPause);
    connect(again, &QPushButton::clicked, this, [this]() {
        movie_->stop();
        movie_->start();
    });

    movie_->jumpToFrame(0);
    progress_->setRange(0, std::max(1, movie_->frameCount() - 1));
    const QSize room = screen()->availableSize() * 0.9;
    resize((movie_->frameRect().size() + QSize(24, 64)).boundedTo(room));
    movie_->start();
    play_->setFocus();
}

void VideoWindow::PlayOrPause() {
    if (movie_->state() == QMovie::NotRunning) {
        movie_->start();
    } else {
        movie_->setPaused(movie_->state() == QMovie::Running);
    }
}

void VideoWindow::ShowFrame() {
    const QImage frame = movie_->currentImage();
    if (frame.isNull()) {
        return;
    }
    // Never larger than it was recorded, because that only blurs the text.
    const qreal scale = devicePixelRatioF();
    const QSize room = (QSizeF(picture_->size()) * scale).toSize().boundedTo(frame.size());
    QImage shown = frame.scaled(room, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    shown.setDevicePixelRatio(scale);
    picture_->setPixmap(QPixmap::fromImage(shown));
    progress_->setValue(movie_->currentFrameNumber());
}

void VideoWindow::ShowState() {
    play_->setText(movie_->state() == QMovie::Running  ? tr("Pause")
                   : movie_->state() == QMovie::Paused ? tr("Go On")
                                                       : tr("Play Again"));
}

void VideoWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    ShowFrame();
}

void VideoWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        close();
    } else {
        QWidget::keyPressEvent(event);
    }
}

} // namespace spark3d::ui::help
