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

void TestSpaceMouse(SpaceMouseController& device, QWidget* parent) {
    SpaceMousePanel dialog(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse Test")),
                           SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Test Device")), parent);
    dialog.setObjectName(QStringLiteral("spaceMouseTest"));
    auto* root = &dialog.Body();

    auto* status = new QLabel(&dialog);
    status->setTextFormat(Qt::RichText);
    status->setObjectName(QStringLiteral("spaceMouseStatus"));
    status->setWordWrap(true);
    root->addWidget(status);

    auto* cap = new SpaceMouseCap(&dialog);
    cap->setMinimumSize(260, 230);
    auto* part = new PartPicture(&dialog);
    auto* pictures = new QHBoxLayout();
    pictures->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Your cap"), cap, &dialog), 1);
    pictures->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "A part, with your settings"), part, &dialog), 1);
    root->addLayout(pictures, 1);

    struct Row {
        SpaceMouseBar* bar = nullptr;
        QLabel* reached = nullptr;
        int lowest = 0;
        int highest = 0;
    };
    std::array<Row, std::size(kSpaceMouseAxes)> rows{};
    auto* values = new QWidget(&dialog);
    auto* grid = new QGridLayout(values);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Reached")), values), 0, 2);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const int line = static_cast<int>(i) + 1;
        rows[i].bar = new SpaceMouseBar(values);
        rows[i].reached = new QLabel(values);
        rows[i].reached->setMinimumWidth(90);
        grid->addWidget(new QLabel(SpaceMouseText(kSpaceMouseAxes[i].label), values), line, 0);
        grid->addWidget(rows[i].bar, line, 1);
        grid->addWidget(rows[i].reached, line, 2);
    }
    grid->setColumnStretch(1, 1);
    root->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Movements"), values, &dialog));

    auto* lights = new QWidget(&dialog);
    auto* lightGrid = new QGridLayout(lights);
    lightGrid->setContentsMargins(0, 0, 0, 0);
    std::array<QLabel*, kMostButtons> buttons{};
    constexpr int kColumns = 4;
    for (int i = 0; i < kMostButtons; ++i) {
        auto* light = new QLabel(QString::fromUtf8(SpaceMouseController::DefaultButtonLabel(i)), lights);
        light->setObjectName(QStringLiteral("spaceMouseLight%1").arg(i));
        light->setAlignment(Qt::AlignCenter);
        light->setMargin(5);
        lightGrid->addWidget(light, i / kColumns, i % kColumns);
        buttons[static_cast<std::size_t>(i)] = light;
    }
    root->addLayout(Titled(QT_TRANSLATE_NOOP("SpaceMouse", "Buttons (they light up, and run no command here)"), lights, &dialog));

    auto* reset = dialog.AddButton(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Start Again")));
    reset->setObjectName(QStringLiteral("spaceMouseReset"));

    uint32_t pressedOnce = 0;
    uint64_t wheelsBefore = device.WheelCount();
    uint64_t counted = device.ReportCount();
    double countedAt = SpaceMouseNow();
    int perSecond = 0;
    double movedAt = countedAt;

    const auto show = [&]() {
        const double now = SpaceMouseNow();
        const double seconds = std::clamp(now - movedAt, 0.0, kLongestStep);
        movedAt = now;
        const SpaceMousePacket held = device.Held(now);
        cap->Show(held);
        if (const auto motion = device.Motion(now); !motion.IsNone()) {
            part->Move(motion, seconds, device.Config());
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& axis = kSpaceMouseAxes[i];
            const int value = axis.sign * held.*axis.raw;
            rows[i].lowest = std::min(rows[i].lowest, value);
            rows[i].highest = std::max(rows[i].highest, value);
            rows[i].bar->SetValue(value);
            rows[i].reached->setText(QStringLiteral("%1 / %2").arg(rows[i].lowest).arg(rows[i].highest));
        }

        const uint32_t down = device.LastButtonMask();
        pressedOnce |= down;
        const int usual = SpaceMouseController::ButtonCount(device.ActiveModel());
        const Theme& theme = CurrentTheme();
        for (int i = 0; i < kMostButtons; ++i) {
            const uint32_t bit = 1u << i;
            auto* light = buttons[static_cast<std::size_t>(i)];
            light->setVisible(i < usual || (pressedOnce & bit) != 0);
            const bool lit = (down & bit) != 0;
            const bool worked = (pressedOnce & bit) != 0;
            const QString style = QStringLiteral("border: %1px solid %2; background: %3; color: %4;")
                                      .arg(worked ? 2 : 1)
                                      .arg((worked ? theme.accent : theme.border).name(),
                                           (lit ? theme.accent : theme.field).name(),
                                           (lit ? theme.accentText : theme.text).name());
            if (light->styleSheet() != style) {
                light->setStyleSheet(style);
            }
        }

        if (now - countedAt >= 0.5) {
            perSecond = static_cast<int>(std::lround(static_cast<double>(device.ReportCount() - counted) / (now - countedAt)));
            counted = device.ReportCount();
            countedAt = now;
        }
        QString text = SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Device: <b>%1</b>"))
                           .arg(SpaceMouseName(device).toHtmlEscaped());
        text += QStringLiteral("<br/>");
        if (device.ReportCount() == 0) {
            text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Nothing received yet. Move the cap."));
        } else if (device.Motion(now).IsNone()) {
            text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "The device works. Its cap is at rest."));
        } else if (perSecond == 0) {
            text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "The cap is moved."));
        } else {
            text += SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Receiving %1 reports per second.")).arg(perSecond);
        }
        if (device.WheelCount() > wheelsBefore) {
            text += QStringLiteral("<br/>") +
                    SpaceMouseText(QT_TRANSLATE_NOOP(
                        "SpaceMouse", "The 3Dconnexion driver also sends mouse wheel movements. Spark Designer leaves them out."));
        }
        if (status->text() != text) {
            status->setText(text);
        }
    };
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&]() {
        part->Reset();
        pressedOnce = 0;
        wheelsBefore = device.WheelCount();
        for (auto& row : rows) {
            row.lowest = row.highest = 0;
        }
        show();
    });

    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, &dialog, show);
    device.SetTested(true);
    show();
    timer.start(kStepMs);
    dialog.exec();
    device.SetTested(false);
}

} // namespace spark3d::ui::desktop
