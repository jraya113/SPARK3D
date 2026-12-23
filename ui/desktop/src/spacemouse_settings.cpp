#include "spacemouse_settings.hpp"

#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr double kSlowest = 0.1;
constexpr double kFastest = 5.0;
constexpr int kLargestDeadzone = 80;
constexpr int kFullScale = 350;

struct SpeedEntry {
    const char* key;
    const char* label;
    double SpaceMouseConfig::*value;
};
constexpr SpeedEntry kSpeeds[] = {
    {"overallSpeed", QT_TRANSLATE_NOOP("SpaceMouse", "Overall speed:"), &SpaceMouseConfig::overallSpeed},
    {"panSpeed", QT_TRANSLATE_NOOP("SpaceMouse", "Move speed:"), &SpaceMouseConfig::translationSpeed},
    {"turnSpeed", QT_TRANSLATE_NOOP("SpaceMouse", "Turn speed:"), &SpaceMouseConfig::rotationSpeed},
    {"zoomSpeed", QT_TRANSLATE_NOOP("SpaceMouse", "Zoom speed:"), &SpaceMouseConfig::zoomSpeed},
};

struct SwitchEntry {
    const char* key;
    const char* label;
    bool SpaceMouseConfig::*value;
};
constexpr SwitchEntry kSwitches[] = {
    {"move", QT_TRANSLATE_NOOP("SpaceMouse", "Move and zoom"), &SpaceMouseConfig::enablePanZoom},
    {"turn", QT_TRANSLATE_NOOP("SpaceMouse", "Turn"), &SpaceMouseConfig::enableRotation},
    {"strongestOnly", QT_TRANSLATE_NOOP("SpaceMouse", "Only the strongest movement at a time"),
     &SpaceMouseConfig::dominantMode},
    {"lockHorizon", QT_TRANSLATE_NOOP("SpaceMouse", "Keep the model upright (lock horizon)"),
     &SpaceMouseConfig::lockHorizonRoll},
};

/// A movement of the cap. `sign` makes the first of the two directions in its name positive.
struct AxisEntry {
    const char* key;
    const char* label;
    bool SpaceMouseConfig::*reverse;
    int16_t SpaceMousePacket::*raw;
    int sign;
};
constexpr AxisEntry kAxes[] = {
    {"reverseRight", QT_TRANSLATE_NOOP("SpaceMouse", "Push right (+) or left (-)"), &SpaceMouseConfig::reverseRight,
     &SpaceMousePacket::tx, 1},
    {"reverseForward", QT_TRANSLATE_NOOP("SpaceMouse", "Push away (+) or towards you (-)"),
     &SpaceMouseConfig::reverseForward, &SpaceMousePacket::ty, -1},
    {"reverseUp", QT_TRANSLATE_NOOP("SpaceMouse", "Pull up (+) or press down (-)"), &SpaceMouseConfig::reverseUp,
     &SpaceMousePacket::tz, -1},
    {"reverseTilt", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt away (+) or towards you (-)"),
     &SpaceMouseConfig::reverseTilt, &SpaceMousePacket::rx, -1},
    {"reverseRoll", QT_TRANSLATE_NOOP("SpaceMouse", "Tilt right (+) or left (-)"), &SpaceMouseConfig::reverseRoll,
     &SpaceMousePacket::ry, -1},
    {"reverseSpin", QT_TRANSLATE_NOOP("SpaceMouse", "Twist clockwise (+) or back (-)"),
     &SpaceMouseConfig::reverseSpin, &SpaceMousePacket::rz, 1},
};

QString Translated(const char* text) {
    return QCoreApplication::translate("SpaceMouse", text);
}

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

SpaceMouseConfig LoadSpaceMouseConfig() {
    SpaceMouseConfig config = SpaceMouseConfig::Default();
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("spaceMouse"));
    for (const auto& entry : kSpeeds) {
        const double value = settings.value(QLatin1String(entry.key), config.*entry.value).toDouble();
        config.*entry.value = std::isfinite(value) ? std::clamp(value, kSlowest, kFastest) : 1.0;
    }
    for (const auto& entry : kSwitches) {
        config.*entry.value = settings.value(QLatin1String(entry.key), config.*entry.value).toBool();
    }
    for (const auto& entry : kAxes) {
        config.*entry.reverse = settings.value(QLatin1String(entry.key), config.*entry.reverse).toBool();
    }
    config.deadzone = static_cast<int16_t>(
        std::clamp(settings.value(QStringLiteral("deadzone"), config.deadzone).toInt(), 0, kLargestDeadzone));
    if (settings.value(QStringLiteral("movesCamera"), false).toBool()) {
        config.navigationMode = SpaceMouseNavigationMode::CameraMode;
    }
    if (settings.value(QStringLiteral("zoomsUpDown"), false).toBool()) {
        config.zoomBy = SpaceMouseZoom::UpDown;
    }
    return config;
}

void SaveSpaceMouseConfig(const SpaceMouseConfig& config) {
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("spaceMouse"));
    for (const auto& entry : kSpeeds) {
        settings.setValue(QLatin1String(entry.key), config.*entry.value);
    }
    for (const auto& entry : kSwitches) {
        settings.setValue(QLatin1String(entry.key), config.*entry.value);
    }
    for (const auto& entry : kAxes) {
        settings.setValue(QLatin1String(entry.key), config.*entry.reverse);
    }
    settings.setValue(QStringLiteral("deadzone"), static_cast<int>(config.deadzone));
    settings.setValue(QStringLiteral("movesCamera"), config.navigationMode == SpaceMouseNavigationMode::CameraMode);
    settings.setValue(QStringLiteral("zoomsUpDown"), config.zoomBy == SpaceMouseZoom::UpDown);
}

bool EditSpaceMouseSettings(SpaceMouseController& device, QWidget* parent) {
    const SpaceMouseConfig before = device.Config();
    auto& config = device.Config();

    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("spaceMouseSettings"));
    dialog.setWindowTitle(Translated(QT_TRANSLATE_NOOP("SpaceMouse", "3Dconnexion SpaceMouse Settings")));
    auto* root = new QVBoxLayout(&dialog);
    auto* model = new QLabel(&dialog);
    root->addWidget(model);

    // Every control writes its setting at once, and `showAll` writes the settings to the controls.
    std::vector<std::function<void()>> showAll;
    auto* form = new QFormLayout();
    const auto addChoice = [&](const char* label, const char* name, const char* first, const char* second,
                               std::function<bool()> isSecond, std::function<void(bool)> choose) {
        auto* box = new QComboBox(&dialog);
        box->setObjectName(QLatin1String(name));
        box->addItems({Translated(first), Translated(second)});
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, [choose](int index) { choose(index == 1); });
        showAll.push_back([box, isSecond]() { box->setCurrentIndex(isSecond() ? 1 : 0); });
        form->addRow(Translated(label), box);
    };
    addChoice(QT_TRANSLATE_NOOP("SpaceMouse", "The cap moves:"), "spaceMouseMode",
              QT_TRANSLATE_NOOP("SpaceMouse", "The model (as in Inventor)"),
              QT_TRANSLATE_NOOP("SpaceMouse", "The camera"),
              [&config]() { return config.navigationMode == SpaceMouseNavigationMode::CameraMode; },
              [&config](bool camera) {
                  config.navigationMode = camera ? SpaceMouseNavigationMode::CameraMode : SpaceMouseNavigationMode::ObjectMode;
              });
    addChoice(QT_TRANSLATE_NOOP("SpaceMouse", "Zoom by:"), "spaceMouseZoom",
              QT_TRANSLATE_NOOP("SpaceMouse", "Pushing the cap away or towards you"),
              QT_TRANSLATE_NOOP("SpaceMouse", "Pulling the cap up or pressing it down"),
              [&config]() { return config.zoomBy == SpaceMouseZoom::UpDown; },
              [&config](bool upDown) {
                  config.zoomBy = upDown ? SpaceMouseZoom::UpDown : SpaceMouseZoom::ForwardBackward;
              });
    for (const auto& entry : kSpeeds) {
        auto* box = new QDoubleSpinBox(&dialog);
        box->setObjectName(QLatin1String(entry.key));
        box->setRange(kSlowest, kFastest);
        box->setSingleStep(0.1);
        QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog, [&config, &entry](double value) { config.*entry.value = value; });
        showAll.push_back([box, &config, &entry]() { box->setValue(config.*entry.value); });
        form->addRow(Translated(entry.label), box);
    }
    auto* deadzone = new QSpinBox(&dialog);
    deadzone->setRange(0, kLargestDeadzone);
    QObject::connect(deadzone, &QSpinBox::valueChanged, &dialog, [&config](int value) { config.deadzone = static_cast<int16_t>(value); });
    showAll.push_back([deadzone, &config]() { deadzone->setValue(config.deadzone); });
    form->addRow(Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Ignore movements below:")), deadzone);
    for (const auto& entry : kSwitches) {
        auto* box = new QCheckBox(Translated(entry.label), &dialog);
        box->setObjectName(QLatin1String(entry.key));
        QObject::connect(box, &QCheckBox::toggled, &dialog, [&config, &entry](bool on) { config.*entry.value = on; });
        showAll.push_back([box, &config, &entry]() { box->setChecked(config.*entry.value); });
        form->addRow(box);
    }
    root->addLayout(form);

    auto* test = new QGroupBox(Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Move the cap to see what it reports")), &dialog);
    auto* grid = new QGridLayout(test);
    std::array<QProgressBar*, std::size(kAxes)> bars{};
    for (int row = 0; row < static_cast<int>(std::size(kAxes)); ++row) {
        const auto& entry = kAxes[row];
        auto* bar = new QProgressBar(test);
        bar->setRange(-kFullScale, kFullScale);
        bar->setFormat(QStringLiteral("%v"));
        bar->setAlignment(Qt::AlignCenter);
        bars[static_cast<std::size_t>(row)] = bar;
        auto* reverse = new QCheckBox(Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Reverse")), test);
        reverse->setObjectName(QLatin1String(entry.key));
        QObject::connect(reverse, &QCheckBox::toggled, &dialog, [&config, &entry](bool on) { config.*entry.reverse = on; });
        showAll.push_back([reverse, &config, &entry]() { reverse->setChecked(config.*entry.reverse); });
        grid->addWidget(new QLabel(Translated(entry.label), test), row, 0);
        grid->addWidget(bar, row, 1);
        grid->addWidget(reverse, row, 2);
    }
    grid->setColumnStretch(1, 1);
    root->addWidget(test);
    const auto showDevice = [&device, &bars, model]() {
        model->setText(Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Device: <b>%1</b>"))
                           .arg(QString::fromLatin1(SpaceMouseController::ModelDisplayName(device.ActiveModel()))));
        const SpaceMousePacket held = device.Held(Now());
        for (std::size_t i = 0; i < bars.size(); ++i) {
            bars[i]->setValue(std::clamp(kAxes[i].sign * held.*kAxes[i].raw, -kFullScale, kFullScale));
        }
    };
    QTimer refresh;
    QObject::connect(&refresh, &QTimer::timeout, &dialog, showDevice);
    refresh.start(50);

    auto* buttons = new QTableWidget(static_cast<int>(config.buttonBindings.size()), 2, &dialog);
    buttons->setHorizontalHeaderLabels({Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Button")),
                                        Translated(QT_TRANSLATE_NOOP("SpaceMouse", "Command"))});
    buttons->horizontalHeader()->setStretchLastSection(true);
    buttons->setEditTriggers(QAbstractItemView::NoEditTriggers);
    buttons->setMinimumHeight(90);
    int row = 0;
    for (const auto& [button, command] : config.buttonBindings) {
        buttons->setItem(row, 0, new QTableWidgetItem(QString::fromUtf8(SpaceMouseController::DefaultButtonLabel(button))));
        buttons->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(command)));
        ++row;
    }
    buttons->resizeColumnToContents(0);
    root->addWidget(buttons);

    auto* box = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &dialog);
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto showSettings = [&showAll]() {
        for (const auto& show : showAll) {
            show();
        }
    };
    QObject::connect(box->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [&]() {
        config = SpaceMouseConfig::Default();
        showSettings();
    });
    root->addWidget(box);

    showSettings();
    showDevice();
    if (dialog.exec() != QDialog::Accepted) {
        config = before;
        return false;
    }
    SaveSpaceMouseConfig(config);
    return true;
}

} // namespace spark3d::ui::desktop
