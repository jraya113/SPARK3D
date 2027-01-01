#include "pdm_preview.hpp"

#include "file_path.hpp"
#include "file_preview.hpp"

#include <QBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QTemporaryDir>

#include <exception>

namespace spark3d::ui::desktop {

namespace {
constexpr int kSize = 640;                    // Pixels
constexpr uint kStackSize = 64 * 1024 * 1024; // Reading a model can go deep.
} // namespace

PdmPreview::PdmPreview(QWidget* parent) : QWidget(parent), worker_(new QObject) {
    setObjectName(QStringLiteral("pdmPreview"));
    setMinimumSize(120, 90);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 6, 8, 6);
    name_ = new QLabel(this);
    name_->setObjectName(QStringLiteral("pdmPreviewName"));
    name_->setTextFormat(Qt::PlainText);
    name_->setAlignment(Qt::AlignCenter);
    name_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); // A long name does not make this wider.
    column->addWidget(name_);
    column->addStretch(1);
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.setObjectName(QStringLiteral("PDM preview"));
    thread_.setStackSize(kStackSize);
    thread_.start(QThread::LowPriority);
}

PdmPreview::~PdmPreview() {
    ++wanted_;
    thread_.quit();
    thread_.wait();
}

QString PdmPreview::Name() const { return name_->text(); }

void PdmPreview::Show(const QString& name, const QImage& picture, const QString& text) {
    ++wanted_;
    name_->setText(name);
    name_->setToolTip(name);
    picture_ = picture;
    text_ = text;
    update();
}

void PdmPreview::Say(const QString& name, const QString& text) { Show(name, {}, text); }

bool PdmPreview::ShowKnown(const QString& name, const QString& key) {
    const auto* picture = known_.object(key);
    if (picture) {
        Show(name, *picture, {});
    }
    return picture != nullptr;
}

void PdmPreview::Make(const QString& name, const QString& key, const PdmCopies& copies) {
    Show(name, {}, tr("Making the preview..."));
    const int number = wanted_;
    QMetaObject::invokeMethod(worker_, [this, number, name, key, copies]() {
        if (number != wanted_) {
            return; // The pointer is over another file by now.
        }
        QString problem;
        QImage picture;
        try {
            picture = PreviewOf(copies.file, kSize, problem, kBestPage, ToPath(copies.folder->path()));
        } catch (const std::exception& error) {
            problem = QString::fromUtf8(error.what());
        }
        QMetaObject::invokeMethod(this, [this, number, name, key, picture, problem]() {
            if (!picture.isNull()) {
                known_.insert(key, new QImage(picture));
            }
            if (number == wanted_) {
                Show(name, picture, picture.isNull() ? tr("No preview. %1").arg(problem) : QString());
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void PdmPreview::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.fillRect(rect(), palette().base());
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    const QRect place = rect().adjusted(8, name_->geometry().bottom() + 6, -8, -8);
    if (picture_.isNull()) {
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(place, Qt::AlignCenter | Qt::TextWordWrap, text_);
        return;
    }
    const qreal ratio = devicePixelRatioF();
    const QSize size = picture_.size().scaled(place.size() * ratio, Qt::KeepAspectRatio).boundedTo(picture_.size());
    QImage shown = picture_.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    shown.setDevicePixelRatio(ratio);
    const QSizeF seen = shown.deviceIndependentSize();
    painter.drawImage(QPointF(place.x() + (place.width() - seen.width()) / 2.0, place.y() + (place.height() - seen.height()) / 2.0), shown);
}

} // namespace spark3d::ui::desktop
