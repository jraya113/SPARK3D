// What Changed in Spark Vault: what changed in a model, in color.
#include "pdm_model_compare.hpp"

#include "beside.hpp"
#include "file_path.hpp"
#include "pdm_copies.hpp"

#include <QComboBox>
#include <QFormLayout>
#include <QGestureEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPinchGesture>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr std::int64_t kMostToFetch = 200 * 1024 * 1024; // Bytes, of both versions with all their parts
constexpr double kDegreesPerSide = 180.0;                // Dragging across the whole picture turns the model by this much.
constexpr double kMostZoom = 40.0;
constexpr double kLeastZoom = 0.2;

QString Q(const std::string& text) { return QString::fromStdString(text); }

} // namespace

PdmTurnedPicture::PdmTurnedPicture(QWidget* parent) : QWidget(parent) {
    painter_.setMaxThreadCount(1);
    setObjectName(QStringLiteral("pdmTurnedPicture"));
    setMinimumSize(260, 260);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::OpenHandCursor);
    grabGesture(Qt::PinchGesture);
}

PdmTurnedPicture::~PdmTurnedPicture() { painter_.waitForDone(); }

void PdmTurnedPicture::SetModel(std::shared_ptr<const ModelVersions> model, const QString& text) {
    model_ = std::move(model);
    text_ = text;
    body_ = -1;
    picture_ = {};
    Paint();
    update();
}

void PdmTurnedPicture::SetShown(ModelVersions::Show show, int body) {
    show_ = show;
    body_ = body;
    Paint();
}

void PdmTurnedPicture::ShowAll() {
    look_ = {};
    Paint();
}

double PdmTurnedPicture::Side() const { return std::max(1, std::min(width(), height())); }

void PdmTurnedPicture::Paint() {
    if (!model_) {
        return;
    }
    if (isPainting_) {
        isWaiting_ = true; // Only the last look counts.
        return;
    }
    isPainting_ = true;
    const int size = std::max(64, qRound(Side() * devicePixelRatioF()));
    painter_.start([this, model = model_, look = look_, show = show_, body = body_, size, isDraft = isMoving_]() {
        const QImage picture = model->Picture(size, look, show, body, isDraft);
        QMetaObject::invokeMethod(this, [this, model, picture]() {
            isPainting_ = false;
            if (model == model_) {
                picture_ = picture;
                update();
            }
            if (std::exchange(isWaiting_, false)) {
                Paint();
            }
        }, Qt::QueuedConnection);
    });
}

void PdmTurnedPicture::Zoom(double factor, const QPointF& at) {
    const double zoom = std::clamp(look_.zoom * factor, kLeastZoom, kMostZoom);
    const double by = zoom / look_.zoom;
    // What is under the pointer stays there.
    const QPointF from = (at - QPointF(width(), height()) / 2.0) / Side();
    look_.x = static_cast<float>(from.x() - (from.x() - look_.x) * by);
    look_.y = static_cast<float>(from.y() - (from.y() - look_.y) * by);
    look_.zoom = static_cast<float>(zoom);
    Paint();
}

void PdmTurnedPicture::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    if (picture_.isNull()) {
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(rect().adjusted(12, 12, -12, -12), static_cast<int>(Qt::AlignCenter) | static_cast<int>(Qt::TextWordWrap), text_);
        return;
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const double side = Side();
    painter.drawImage(QRectF((width() - side) / 2.0, (height() - side) / 2.0, side, side), picture_);
}

void PdmTurnedPicture::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    Paint();
}

void PdmTurnedPicture::mousePressEvent(QMouseEvent* event) {
    last_ = event->position();
    isMoving_ = true;
    setCursor(Qt::ClosedHandCursor);
}

void PdmTurnedPicture::mouseMoveEvent(QMouseEvent* event) {
    if (!isMoving_) {
        return;
    }
    const QPointF way = (event->position() - last_) / Side();
    last_ = event->position();
    if (event->buttons().testFlag(Qt::LeftButton) && !event->modifiers().testFlag(Qt::ShiftModifier)) {
        look_.turn = static_cast<float>(std::remainder(look_.turn - way.x() * kDegreesPerSide, 360.0));
        look_.tilt = static_cast<float>(std::clamp(look_.tilt + way.y() * kDegreesPerSide, -87.0, 87.0));
    } else {
        look_.x += static_cast<float>(way.x());
        look_.y += static_cast<float>(way.y());
    }
    Paint();
}

void PdmTurnedPicture::mouseReleaseEvent(QMouseEvent*) {
    isMoving_ = false;
    setCursor(Qt::OpenHandCursor);
    Paint(); // With smooth edges
}

void PdmTurnedPicture::mouseDoubleClickEvent(QMouseEvent*) { ShowAll(); }

void PdmTurnedPicture::wheelEvent(QWheelEvent* event) {
    Zoom(std::pow(1.0015, event->angleDelta().y()), event->position());
    event->accept();
}

bool PdmTurnedPicture::event(QEvent* event) {
    if (event->type() == QEvent::Gesture) {
        if (const auto* pinch = static_cast<QPinchGesture*>(static_cast<QGestureEvent*>(event)->gesture(Qt::PinchGesture))) {
            Zoom(pinch->scaleFactor(), mapFromGlobal(pinch->centerPoint()));
            return true;
        }
    }
    return QWidget::event(event);
}

bool PdmModelCompareDialog::Takes(const FileInfo& file) { return file.version > 1 && package::IsModel(KindOf(file)); }

PdmModelCompareDialog::PdmModelCompareDialog(PdmSession& session, FileInfo file, QWidget* parent, int before, int after)
    : PdmListDialog("pdmModelCompareDialog", tr("What Changed in %1").arg(Q(file.name)), session, parent), session_(session), file_(std::move(file)) {
    const bool isNarrow = screen()->availableGeometry().width() < 700; // A phone
    auto* sides = new QSplitter(isNarrow ? Qt::Vertical : Qt::Horizontal, this);
    sides->setChildrenCollapsible(false);
    sides->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    sides->addWidget(PictureSide());
    sides->addWidget(ListSide());
    sides->setSizes({560, 360});
    form_->addRow(sides);
    AddState("pdmModelCompareState");
    Finish();
    resize(960, 640);
    Load<std::vector<VersionInfo>>([id = file_.id](PdmSession::Access& access) { return access.client->Details(id).versions; },
                                   [this, before, after](const std::vector<VersionInfo>& versions) { Offer(versions, before, after); }, {});
}

PdmModelCompareDialog::~PdmModelCompareDialog() { ++*asked_; }

QWidget* PdmModelCompareDialog::PictureSide() {
    auto* side = new QWidget(this);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    const auto choice = [&](const char* name, const QString& label) {
        auto* row = new QHBoxLayout;
        auto* box = new QComboBox(side);
        box->setObjectName(QString::fromLatin1(name));
        auto* text = new QLabel(label, side);
        text->setBuddy(box);
        row->addWidget(text);
        row->addWidget(box, 1);
        column->addLayout(row);
        return box;
    };
    before_ = choice("pdmModelBefore", tr("From"));
    after_ = choice("pdmModelAfter", tr("To"));
    picture_ = new PdmTurnedPicture(side);
    column->addWidget(picture_, 1);
    show_ = choice("pdmModelShow", tr("Show"));
    show_->addItems({tr("What changed"), tr("The version before"), tr("The version after")});
    connect(before_, &QComboBox::currentIndexChanged, this, &PdmModelCompareDialog::Fetch);
    connect(after_, &QComboBox::currentIndexChanged, this, &PdmModelCompareDialog::Fetch);
    connect(show_, &QComboBox::currentIndexChanged, this, &PdmModelCompareDialog::Choose);
    return side;
}

QWidget* PdmModelCompareDialog::ListSide() {
    auto* side = new QWidget(this);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    summary_ = new QLabel(side);
    summary_->setObjectName(QStringLiteral("pdmModelSummary"));
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    column->addWidget(summary_);
    const auto list = [&](const char* name, const QString& label) {
        auto* out = new QListWidget(side);
        out->setObjectName(QString::fromLatin1(name));
        out->setWordWrap(true);
        auto* text = new QLabel(label, side);
        text->setBuddy(out);
        text->setWordWrap(true);
        column->addWidget(text);
        column->addWidget(out, 1);
        return out;
    };
    bodies_ = list("pdmModelBodies", tr("Bodies that changed. Click one to see only that:"));
    values_ = list("pdmModelValues", tr("Sizes and features that changed:"));
    connect(bodies_, &QListWidget::currentRowChanged, this, &PdmModelCompareDialog::Choose);
    auto* row = new QHBoxLayout;
    AddButton(*row, "pdmModelShowAll", tr("Show All"), []() { return true; }, [this]() {
        bodies_->setCurrentRow(-1);
        bodies_->clearSelection();
        picture_->ShowAll();
    });
    row->addStretch();
    column->addLayout(row);
    return side;
}

void PdmModelCompareDialog::Offer(const std::vector<VersionInfo>& versions, int before, int after) {
    {
        const QSignalBlocker quietBefore(before_);
        const QSignalBlocker quietAfter(after_);
        for (const auto& version : versions) {
            const QString text = (version.released ? tr("Version %1, revision %2, released") : tr("Version %1, revision %2")).arg(version.number).arg(Q(version.revision));
            before_->addItem(text, version.number);
            after_->addItem(text, version.number);
        }
        after_->setCurrentIndex(std::max(0, after_->findData(after)));
        int row = before_->findData(before);
        if (row < 0) {
            row = std::min(after_->currentIndex() + 1, before_->count() - 1);
            for (int i = after_->currentIndex() + 1; i < before_->count(); ++i) {
                if (versions[static_cast<std::size_t>(i)].released) { // The last one that was approved says more than the one before.
                    row = i;
                    break;
                }
            }
        }
        before_->setCurrentIndex(row);
    }
    Fetch();
}

void PdmModelCompareDialog::Fetch() {
    const int number = ++*asked_;
    bodies_->clear();
    values_->clear();
    summary_->clear();
    picture_->SetModel({}, tr("Getting both versions..."));
    const QPointer<PdmModelCompareDialog> self(this);
    session_.Run<Copies>(
        {},
        [id = file_.id, before = before_->currentData().toInt(), after = after_->currentData().toInt()](PdmSession::Access& access) {
            const auto older = FetchVersion(*access.client, id, before);
            const auto newer = FetchVersion(*access.client, id, after);
            std::int64_t size = 0;
            for (const auto* list : {&older, &newer}) {
                for (const auto& item : *list) {
                    size += item.size;
                }
            }
            return older.empty() || newer.empty() || size > kMostToFetch ? Copies{} : Copies{CopyAside(*access.files, older), CopyAside(*access.files, newer)};
        },
        [self, number](const Copies& copies) {
            if (!self || number != *self->asked_) {
                return;
            }
            if (!copies.after.folder) {
                self->Show(nullptr, tr("These versions are too large to compare here."));
                return;
            }
            self->Compare(copies);
        },
        [self, number](const PdmSession::Problem& problem) {
            if (self && number == *self->asked_) {
                self->Show(nullptr, QString::fromUtf8(problem.what()));
            }
        });
}

void PdmModelCompareDialog::Compare(const Copies& copies) {
    picture_->SetModel({}, tr("Comparing. This can take a while for a large model..."));
    struct Compared {
        std::shared_ptr<const ModelVersions> model;
        QString problem;
    };
    const int number = *asked_;
    DoBeside(
        *this,
        [copies, number, asked = asked_]() {
            const auto goesOn = [&]() { return number == *asked; };
            Compared out;
            try {
                const auto in = [](const PdmCopies& version) { return ModelVersions::Version{version.file, ToPath(version.folder->path())}; };
                out.model = goesOn() ? ModelVersions::Read(in(copies.before), in(copies.after), out.problem, goesOn) : nullptr;
            } catch (const std::exception& error) {
                out.problem = QString::fromUtf8(error.what());
            }
            return out;
        },
        [this, number](const Compared& compared) {
            if (number == *asked_) {
                Show(compared.model, compared.problem);
            }
        });
}

void PdmModelCompareDialog::Show(const std::shared_ptr<const ModelVersions>& model, const QString& problem) {
    if (model) {
        summary_->setText(model->Summary());
        const QSignalBlocker quiet(bodies_);
        bodies_->addItems(model->Bodies());
        values_->addItems(model->Values());
    }
    picture_->SetModel(model, model ? tr("Drawing the picture...") : tr("No picture. %1").arg(problem));
    Choose();
}

void PdmModelCompareDialog::Choose() {
    picture_->SetShown(static_cast<ModelVersions::Show>(std::max(0, show_->currentIndex())), bodies_->currentRow());
}

} // namespace spark3d::ui::desktop
