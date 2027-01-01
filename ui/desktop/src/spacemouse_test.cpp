#include "spacemouse_test.hpp"

#include "spacemouse_axes.hpp"
#include "spacemouse_bar.hpp"
#include "spacemouse_cap.hpp"
#include "spacemouse_panel.hpp"
#include "theme.hpp"

#include "spark3d/viewport/camera_math.hpp"

#include <QCoreApplication>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec3;

constexpr int kStepMs = 15;
constexpr double kLongestStep = 0.1;
constexpr int kMostButtons = 32;

/// A part that moves the way the 3D view would, with the settings of the user.
class PartPicture final : public QWidget {
public:
    explicit PartPicture(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("spaceMousePart"));
        setMinimumSize(260, 230);
        Reset();
    }

    void Reset() {
        camera_ = {};
        camera_.position = {70.0, -115.0, 75.0};
        update();
    }

    void Move(const SpaceMouseMotion& motion, double seconds, const SpaceMouseConfig& config) {
        const auto vertical = config.lockHorizonRoll ? std::optional(Vec3{0.0, 0.0, 1.0}) : std::nullopt;
        camera_ = MovedCamera(camera_, motion, seconds, {}, config.navigationMode, vertical);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& theme = CurrentTheme();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        constexpr Vec3 kHalf{28.0, 20.0, 12.0};
        struct Side {
            std::array<int, 4> corners; // Bits 0, 1 and 2 choose the far end along x, y and z
            Vec3 normal;
            const char* name;
        };
        // Each starts at the lower left corner of its name.
        static constexpr Side kSides[] = {
            {{0, 1, 5, 4}, {0, -1, 0}, QT_TRANSLATE_NOOP("SpaceMouse", "FRONT")},
            {{3, 2, 6, 7}, {0, 1, 0}, QT_TRANSLATE_NOOP("SpaceMouse", "BACK")},
            {{1, 3, 7, 5}, {1, 0, 0}, QT_TRANSLATE_NOOP("SpaceMouse", "RIGHT")},
            {{2, 0, 4, 6}, {-1, 0, 0}, QT_TRANSLATE_NOOP("SpaceMouse", "LEFT")},
            {{4, 5, 7, 6}, {0, 0, 1}, QT_TRANSLATE_NOOP("SpaceMouse", "TOP")},
            {{2, 3, 1, 0}, {0, 0, -1}, QT_TRANSLATE_NOOP("SpaceMouse", "BOTTOM")},
        };
        std::array<QPointF, 8> seen;
        for (int i = 0; i < 8; ++i) {
            const auto at = viewport::ProjectToScreen(
                camera_, width(), height(),
                {(i & 1) ? kHalf.x : -kHalf.x, (i & 2) ? kHalf.y : -kHalf.y, (i & 4) ? kHalf.z : -kHalf.z});
            if (!at) {
                return; // The camera flew into the part.
            }
            seen[static_cast<std::size_t>(i)] = {at->x, at->y};
        }
        const auto axes = viewport::AxesOf(camera_);
        for (const auto& side : kSides) {
            QPolygonF outline;
            double area = 0.0;
            for (std::size_t i = 0; i < 4; ++i) {
                outline << seen[static_cast<std::size_t>(side.corners[i])];
            }
            for (qsizetype i = 0; i < 4; ++i) {
                const QPointF& a = outline[i];
                const QPointF& b = outline[(i + 1) % 4];
                area += a.x() * b.y() - b.x() * a.y();
            }
            if (area >= 0.0) {
                continue; // Seen from behind
            }
            const double facing = std::abs(
                side.normal.x * axes.forward.x + side.normal.y * axes.forward.y + side.normal.z * axes.forward.z);
            painter.setPen(QPen(theme.text, 1.5));
            painter.setBrush(MixedColor(theme.accent, theme.surface, 0.25 + 0.5 * facing));
            painter.drawPolygon(outline);

            QTransform onto;
            constexpr double kWide = 120.0;
            constexpr double kHigh = 70.0;
            const QPolygonF flat{QPointF(0, kHigh), QPointF(kWide, kHigh), QPointF(kWide, 0), QPointF(0, 0)};
            if (QTransform::quadToQuad(flat, outline, onto)) {
                painter.save();
                painter.setTransform(onto, true);
                QFont font = painter.font();
                font.setPixelSize(20);
                font.setBold(true);
                painter.setFont(font);
                painter.drawText(QRectF(0, 0, kWide, kHigh), Qt::AlignCenter, SpaceMouseText(side.name));
                painter.restore();
            }
        }
    }

private:
    viewport::CameraState camera_;
};

QVBoxLayout* Titled(const char* title, QWidget* content, QWidget* parent) {
    auto* layout = new QVBoxLayout();
    SpaceMousePanel::AddHeading(*layout, SpaceMouseText(title), parent);
    layout->addWidget(content, 1);
    return layout;
}

} // namespace

namespace {

/// The window that shows what a 3D mouse sends
class SpaceMouseTest {
public:
    SpaceMouseTest(SpaceMouseController& device, QWidget* parent) : device_(device), parent_(parent) {}

    void Run();

private:
    struct Row {
        SpaceMouseBar* bar = nullptr;
        QLabel* reached = nullptr;
        int lowest = 0;
        int highest = 0;
    };

    void BuildAxes();
    void BuildLights();
    void Show();
    void ShowButtons();
    void ShowStatus(double now);

    SpaceMouseController& device_;
    QWidget* parent_;
    SpaceMousePanel dialog_{SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse Test")),
                            SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Test Device")), parent_};
    QVBoxLayout* root_ = nullptr;
    QLabel* status_ = nullptr;
    SpaceMouseCap* cap_ = nullptr;
    PartPicture* part_ = nullptr;
    std::array<Row, std::size(kSpaceMouseAxes)> rows_{};
    std::array<QLabel*, kMostButtons> buttons_{};
    uint32_t pressedOnce_ = 0;
    uint64_t wheelsBefore_ = 0;
    uint64_t counted_ = 0;
    double countedAt_ = 0.0;
    int perSecond_ = 0;
    double movedAt_ = 0.0;
};

void SpaceMouseTest::Run() {
    dialog_.setObjectName(QStringLiteral("spaceMouseTest"));
    root_ = &dialog_.Body();

    status_ = new QLabel(&dialog_);
    status_->setTextFormat(Qt::RichText);
    status_->setObjectName(QStringLiteral("spaceMouseStatus"));
    status_->setWordWrap(true);
    root_->addWidget(status_);

    cap_ = new SpaceMouseCap(&dialog_);
    cap_->setMinimumSize(260, 230);
    part_ = new PartPicture(&dialog_);
    auto* pictures = new QHBoxLayout();
    pictures->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Your cap"), cap_, &dialog_), 1);
    pictures->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "A part, with your settings"), part_, &dialog_), 1);
    root_->addLayout(pictures, 1);

    BuildAxes();

    BuildLights();

    auto* reset = dialog_.AddButton(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Start Again")));
    reset->setObjectName(QStringLiteral("spaceMouseReset"));

    wheelsBefore_ = device_.WheelCount();
    counted_ = device_.ReportCount();
    countedAt_ = SpaceMouseNow();
    movedAt_ = countedAt_;

    QObject::connect(reset, &QPushButton::clicked, &dialog_, [&]() {
        part_->Reset();
        pressedOnce_ = 0;
        wheelsBefore_ = device_.WheelCount();
        for (auto& row : rows_) {
            row.lowest = row.highest = 0;
        }
        Show();
    });

    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, &dialog_, [this]() { Show(); });
    device_.SetTested(true);
    Show();
    timer.start(kStepMs);
    dialog_.exec();
    device_.SetTested(false);
}

void SpaceMouseTest::BuildAxes() {
    auto* values = new QWidget(&dialog_);
    auto* grid = new QGridLayout(values);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Reached")), values), 0, 2);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const int line = static_cast<int>(i) + 1;
        rows_[i].bar = new SpaceMouseBar(values);
        rows_[i].reached = new QLabel(values);
        rows_[i].reached->setMinimumWidth(90);
        grid->addWidget(new QLabel(SpaceMouseText(kSpaceMouseAxes[i].label), values), line, 0);
        grid->addWidget(rows_[i].bar, line, 1);
        grid->addWidget(rows_[i].reached, line, 2);
    }
    grid->setColumnStretch(1, 1);
    root_->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Movements"), values, &dialog_));
}

void SpaceMouseTest::BuildLights() {
    auto* lights = new QWidget(&dialog_);
    auto* lightGrid = new QGridLayout(lights);
    lightGrid->setContentsMargins(0, 0, 0, 0);
    constexpr int kColumns = 4;
    for (int i = 0; i < kMostButtons; ++i) {
        auto* light = new QLabel(QString::fromUtf8(SpaceMouseController::DefaultButtonLabel(i)), lights);
        light->setObjectName(QStringLiteral("spaceMouseLight%1").arg(i));
        light->setAlignment(Qt::AlignCenter);
        light->setMargin(5);
        lightGrid->addWidget(light, i / kColumns, i % kColumns);
        buttons_[static_cast<std::size_t>(i)] = light;
    }
    root_->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Buttons (they light up, and run no command here)"), lights, &dialog_));
}

void SpaceMouseTest::Show() {
    const double now = SpaceMouseNow();
    const double seconds = std::clamp(now - movedAt_, 0.0, kLongestStep);
    movedAt_ = now;
    const SpaceMousePacket held = device_.Held(now);
    cap_->Show(held);
    if (const auto motion = device_.Motion(now); !motion.IsNone()) {
        part_->Move(motion, seconds, device_.Config());
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& axis = kSpaceMouseAxes[i];
        const int value = axis.sign * held.*axis.raw;
        rows_[i].lowest = std::min(rows_[i].lowest, value);
        rows_[i].highest = std::max(rows_[i].highest, value);
        rows_[i].bar->SetValue(value);
        rows_[i].reached->setText(QStringLiteral("%1 / %2").arg(rows_[i].lowest).arg(rows_[i].highest));
    }

    ShowButtons();

    ShowStatus(now);
}

void SpaceMouseTest::ShowButtons() {
    const uint32_t down = device_.LastButtonMask();
    pressedOnce_ |= down;
    const int usual = SpaceMouseController::ButtonCount(device_.ActiveModel());
    const Theme& theme = CurrentTheme();
    for (int i = 0; i < kMostButtons; ++i) {
        const uint32_t bit = 1u << i;
        auto* light = buttons_[static_cast<std::size_t>(i)];
        light->setVisible(i < usual || (pressedOnce_ & bit) != 0);
        const bool lit = (down & bit) != 0;
        const bool worked = (pressedOnce_ & bit) != 0;
        const QString style = QStringLiteral("border: %1px solid %2; background: %3; color: %4;")
                                  .arg(worked ? 2 : 1)
                                  .arg((worked ? theme.accent : theme.border).name(),
                                       (lit ? theme.accent : theme.field).name(),
                                       (lit ? theme.accentText : theme.text).name());
        if (light->styleSheet() != style) {
            light->setStyleSheet(style);
        }
    }
}

void SpaceMouseTest::ShowStatus(double now) {
    if (now - countedAt_ >= 0.5) {
        perSecond_ = static_cast<int>(std::lround(static_cast<double>(device_.ReportCount() - counted_) / (now - countedAt_)));
        counted_ = device_.ReportCount();
        countedAt_ = now;
    }
    QString text = SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Device: <b>%1</b>"))
                       .arg(SpaceMouseName(device_).toHtmlEscaped());
    text += QStringLiteral("<br/>");
    if (device_.ReportCount() == 0) {
        text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Nothing received yet. Move the cap."));
    } else if (device_.Motion(now).IsNone()) {
        text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "The device works. Its cap is at rest."));
    } else if (perSecond_ == 0) {
        text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "The cap is moved."));
    } else {
        text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Receiving %1 reports per second.")).arg(perSecond_);
    }
    if (device_.WheelCount() > wheelsBefore_) {
        text += QStringLiteral("<br/>") +
                SpaceMouseText(QT_TRANSLATE_NOOP(
                    "SpaceMouse", "The 3Dconnexion driver also sends mouse wheel movements. Spark Designer leaves them out."));
    }
    if (status_->text() != text) {
        status_->setText(text);
    }
}

} // namespace

void TestSpaceMouse(SpaceMouseController& device, QWidget* parent) {
    SpaceMouseTest(device, parent).Run();
}

} // namespace spark3d::ui::desktop
