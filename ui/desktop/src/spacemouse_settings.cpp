#include "spacemouse_settings.hpp"

#include "settings.hpp"
#include "spacemouse_axes.hpp"
#include "spacemouse_axis_picture.hpp"
#include "spacemouse_buttons.hpp"
#include "spacemouse_cap.hpp"
#include "spacemouse_panel.hpp"
#include "spacemouse_test.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr double kFastest = 5.0;
constexpr double kSlowest = 1.0 / kFastest;
constexpr int kSliderEnd = 100;
constexpr int kLargestDeadzone = 80;

struct SwitchEntry {
    const char* key;
    const char* label;
    bool SpaceMouseConfig::*value;
};
constexpr SwitchEntry kNavigation[] = {
    {"move", QT_TRANSLATE_NOOP("SpaceMouse", "Pan / Zoom"), &SpaceMouseConfig::enablePanZoom},
    {"turn", QT_TRANSLATE_NOOP("SpaceMouse", "Rotation"), &SpaceMouseConfig::enableRotation},
    {"strongestOnly", QT_TRANSLATE_NOOP("SpaceMouse", "Dominant"), &SpaceMouseConfig::dominantMode},
};
constexpr SwitchEntry kLockHorizon{"lockHorizon", QT_TRANSLATE_NOOP("SpaceMouse", "Lock Horizon"),
                                   &SpaceMouseConfig::lockHorizonRoll};

/// Calls `use` with the key and the value of every setting that is on or off.
template <typename Config, typename Use>
void ForEachSwitch(Config& config, const Use& use) {
    for (const auto& entry : kNavigation) {
        use(QString::fromLatin1(entry.key), config.*entry.value);
    }
    use(QString::fromLatin1(kLockHorizon.key), config.*kLockHorizon.value);
    for (const auto& axis : kSpaceMouseAxes) {
        use(axis.Key("active"), config.*axis.active);
        use(axis.Key("reverse"), config.*axis.reverse);
    }
}

/// Calls `use` with the key and the value of every speed.
template <typename Config, typename Use>
void ForEachSpeed(Config& config, const Use& use) {
    use(QStringLiteral("overallSpeed"), config.overallSpeed);
    for (const auto& axis : kSpaceMouseAxes) {
        use(axis.Key("speed"), config.*axis.speed);
    }
}

QString ButtonKey(int button) {
    return QStringLiteral("button%1").arg(button);
}

/// A slider for a speed, with the normal speed in the middle.
QSlider* SpeedSlider(const QString& key, double& speed, QWidget* parent) {
    auto* slider = new QSlider(Qt::Horizontal, parent);
    slider->setObjectName(key);
    slider->setRange(-kSliderEnd, kSliderEnd);
    slider->setPageStep(kSliderEnd / 10);
    QObject::connect(slider, &QSlider::valueChanged, slider, [slider, &speed](int value) {
        speed = std::pow(kFastest, value / static_cast<double>(kSliderEnd));
        slider->setToolTip(QStringLiteral("%1 %").arg(std::lround(100.0 * speed)));
    });
    return slider;
}

int SliderValue(double speed) {
    return static_cast<int>(std::lround(kSliderEnd * std::log(speed) / std::log(kFastest)));
}

} // namespace

SpaceMouseConfig LoadSpaceMouseConfig() {
    SpaceMouseConfig config = SpaceMouseConfig::Default();
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("spaceMouse"));
    ForEachSpeed(config, [&settings](const QString& key, double& speed) {
        const double value = settings.value(key, 1.0).toDouble();
        speed = std::isfinite(value) ? std::clamp(value, kSlowest, kFastest) : 1.0;
    });
    ForEachSwitch(config, [&settings](const QString& key, bool& on) { on = settings.value(key, on).toBool(); });
    config.deadzone = static_cast<int16_t>(
        std::clamp(settings.value(QStringLiteral("deadzone"), config.deadzone).toInt(), 0, kLargestDeadzone));
    if (settings.value(QStringLiteral("movesCamera"), false).toBool()) {
        config.navigationMode = SpaceMouseNavigationMode::CameraMode;
    }
    if (settings.value(QStringLiteral("zoomsUpDown"), false).toBool()) {
        config.zoomBy = SpaceMouseZoom::UpDown;
    }
    for (auto& [button, command] : config.buttonBindings) {
        command = settings.value(ButtonKey(button), QString::fromStdString(command)).toString().toStdString();
    }
    return config;
}

void SaveSpaceMouseConfig(const SpaceMouseConfig& config) {
    QSettings settings = Settings();
    settings.beginGroup(QStringLiteral("spaceMouse"));
    ForEachSpeed(config, [&settings](const QString& key, double speed) { settings.setValue(key, speed); });
    ForEachSwitch(config, [&settings](const QString& key, bool on) { settings.setValue(key, on); });
    settings.setValue(QStringLiteral("deadzone"), static_cast<int>(config.deadzone));
    settings.setValue(QStringLiteral("movesCamera"), config.navigationMode == SpaceMouseNavigationMode::CameraMode);
    settings.setValue(QStringLiteral("zoomsUpDown"), config.zoomBy == SpaceMouseZoom::UpDown);
    // Only what the user chose, so that better defaults still arrive.
    const auto usual = SpaceMouseConfig::Default().buttonBindings;
    for (const auto& [button, command] : config.buttonBindings) {
        if (const auto same = usual.find(button); same != usual.end() && same->second == command) {
            settings.remove(ButtonKey(button));
        } else {
            settings.setValue(ButtonKey(button), QString::fromStdString(command));
        }
    }
}

namespace {

/// The window for all settings of a 3D mouse
class AdvancedSettings {
public:
    AdvancedSettings(QWidget* parent, SpaceMouseConfig& config) : parent_(parent), config_(config) {}

    void Run();

private:
    QCheckBox* AddSwitch(const QString& key, const char* label, bool& value, QWidget* owner);
    /// Two choices. The second one is on while `isSecond`.
    void AddChoice(QVBoxLayout& layout, QWidget* owner, const char* name, const char* first, const char* firstHelp,
                   const char* second, const char* secondHelp, std::function<bool()> isSecond, std::function<void(bool)> choose);
    void BuildMotion();
    void BuildTabs();
    void ShowSettings();

    QWidget* parent_;
    SpaceMouseConfig& config_;
    SpaceMousePanel dialog_{SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse Advanced Settings")),
                            SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Advanced Settings")), parent_};
    std::vector<std::function<void()>> showAll_;
    QHBoxLayout* columns_ = nullptr;
};

void AdvancedSettings::Run() {
    dialog_.setObjectName(QStringLiteral("spaceMouseAdvanced"));

    // Every control writes its setting at once, and `showAll` writes the settings to the controls.

    BuildMotion();

    BuildTabs();

    auto* restore = dialog_.AddButton(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Restore Defaults")));
    restore->setObjectName(QStringLiteral("spaceMouseRestore"));
    QObject::connect(restore, &QPushButton::clicked, &dialog_, [&]() {
        // The overall speed and the buttons have windows of their own.
        SpaceMouseConfig usual = SpaceMouseConfig::Default();
        usual.overallSpeed = config_.overallSpeed;
        usual.buttonBindings = config_.buttonBindings;
        config_ = usual;
        ShowSettings();
    });
    ShowSettings();
    dialog_.exec();
}

QCheckBox* AdvancedSettings::AddSwitch(const QString& key, const char* label, bool& value, QWidget* owner) {
    auto* box = new QCheckBox(label ? SpaceMouseText(label) : QString(), owner);
    box->setObjectName(key);
    QObject::connect(box, &QCheckBox::toggled, &dialog_, [&value](bool on) { value = on; });
    showAll_.push_back([box, &value]() { box->setChecked(value); });
    return box;
}

void AdvancedSettings::AddChoice(QVBoxLayout& layout, QWidget* owner, const char* name, const char* first, const char* firstHelp,
                                 const char* second, const char* secondHelp, std::function<bool()> isSecond,
                                 std::function<void(bool)> choose) {
    auto* group = new QButtonGroup(&dialog_);
    auto* one = new QRadioButton(SpaceMouseText(first), owner);
    auto* two = new QRadioButton(SpaceMouseText(second), owner);
    two->setObjectName(QLatin1String(name));
    one->setToolTip(SpaceMouseText(firstHelp));
    two->setToolTip(SpaceMouseText(secondHelp));
    for (auto* button : {one, two}) {
        group->addButton(button);
        layout.addWidget(button);
    }
    QObject::connect(two, &QRadioButton::toggled, &dialog_, choose);
    showAll_.push_back([one, two, isSecond]() { (isSecond() ? two : one)->setChecked(true); });
}

void AdvancedSettings::BuildMotion() {
    columns_ = new QHBoxLayout();
    columns_->setSpacing(26);
    dialog_.Body().addLayout(columns_, 1);
    auto* left = new QVBoxLayout();
    left->setSpacing(8);
    columns_->addLayout(left);
    SpaceMousePanel::AddHeading(*left, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Navigation")), &dialog_)->setMinimumWidth(170);
    for (const auto& entry : kNavigation) {
        left->addWidget(AddSwitch(QLatin1String(entry.key), entry.label, config_.*entry.value, &dialog_));
    }
    dialog_.findChild<QCheckBox*>(QStringLiteral("strongestOnly"))
        ->setToolTip(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Follows only the strongest movement at a time.")));
    left->addSpacing(12);
    SpaceMousePanel::AddHeading(*left, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Zoom Direction")), &dialog_);
    AddChoice(
        *left, &dialog_, "spaceMouseZoom", QT_TRANSLATE_NOOP("SpaceMouse", "Forward / Backward"),
        QT_TRANSLATE_NOOP("SpaceMouse", "Push the cap away or towards you to zoom."),
        QT_TRANSLATE_NOOP("SpaceMouse", "Up / Down"),
        QT_TRANSLATE_NOOP("SpaceMouse", "Pull the cap up or press it down to zoom."),
        [this]() { return config_.zoomBy == SpaceMouseZoom::UpDown; },
        [this](bool upDown) { config_.zoomBy = upDown ? SpaceMouseZoom::UpDown : SpaceMouseZoom::ForwardBackward; });
    left->addSpacing(12);
    SpaceMousePanel::AddHeading(*left, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Ignore Movements Below")), &dialog_);
    auto* deadzone = new QSpinBox(&dialog_);
    deadzone->setObjectName(QStringLiteral("deadzone"));
    deadzone->setRange(0, kLargestDeadzone);
    deadzone->setToolTip(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Raise this if the model drifts while you do not touch the cap.")));
    QObject::connect(deadzone, &QSpinBox::valueChanged, &dialog_, [this](int value) { config_.deadzone = static_cast<int16_t>(value); });
    showAll_.push_back([this, deadzone]() { deadzone->setValue(config_.deadzone); });
    left->addWidget(deadzone, 0, Qt::AlignLeft);
    left->addStretch(1);
}

void AdvancedSettings::BuildTabs() {
    auto* tabs = new QTabWidget(&dialog_);
    tabs->setObjectName(QStringLiteral("spaceMouseTabs"));
    columns_->addWidget(tabs, 1);
    auto* modes = new QWidget(tabs);
    auto* modeLayout = new QVBoxLayout(modes);
    modeLayout->setContentsMargins(0, 12, 0, 0);
    AddChoice(
        *modeLayout, modes, "spaceMouseMode", QT_TRANSLATE_NOOP("SpaceMouse", "Object Mode"),
        QT_TRANSLATE_NOOP("SpaceMouse", "The model follows the cap, as if you held it in your hand."),
        QT_TRANSLATE_NOOP("SpaceMouse", "Fly Mode"), QT_TRANSLATE_NOOP("SpaceMouse", "The cap flies a camera through the scene."),
        [this]() { return config_.navigationMode == SpaceMouseNavigationMode::CameraMode; },
        [this](bool camera) {
            config_.navigationMode = camera ? SpaceMouseNavigationMode::CameraMode : SpaceMouseNavigationMode::ObjectMode;
        });
    auto* lock = AddSwitch(QLatin1String(kLockHorizon.key), kLockHorizon.label, config_.*kLockHorizon.value, modes);
    lock->setToolTip(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Keeps the model upright.")));
    modeLayout->addWidget(lock);
    modeLayout->addStretch(1);
    tabs->addTab(modes, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Navigation Modes")));

    auto* speeds = new QWidget(tabs);
    auto* grid = new QGridLayout(speeds);
    grid->setContentsMargins(0, 8, 0, 0);
    grid->setHorizontalSpacing(14);
    grid->addWidget(new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Active")), speeds), 0, 1, Qt::AlignCenter);
    grid->addWidget(new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Reverse")), speeds), 0, 3, Qt::AlignCenter);
    for (int i = 0; i < static_cast<int>(std::size(kSpaceMouseAxes)); ++i) {
        const auto& axis = kSpaceMouseAxes[i];
        auto* picture = new SpaceMouseAxisPicture(i, speeds);
        auto* active = AddSwitch(axis.Key("active"), nullptr, config_.*axis.active, speeds);
        auto* slider = SpeedSlider(axis.Key("speed"), config_.*axis.speed, speeds);
        slider->setMinimumWidth(190);
        showAll_.push_back([this, slider, &axis]() { slider->setValue(SliderValue(config_.*axis.speed)); });
        auto* reverse = AddSwitch(axis.Key("reverse"), nullptr, config_.*axis.reverse, speeds);
        picture->setToolTip(SpaceMouseText(axis.label));
        for (QWidget* control : {static_cast<QWidget*>(active), static_cast<QWidget*>(slider), static_cast<QWidget*>(reverse)}) {
            control->setAccessibleName(SpaceMouseText(axis.label));
        }
        grid->addWidget(picture, i + 1, 0);
        grid->addWidget(active, i + 1, 1, Qt::AlignCenter);
        grid->addWidget(slider, i + 1, 2);
        grid->addWidget(reverse, i + 1, 3, Qt::AlignCenter);
    }
    grid->setColumnStretch(2, 1);
    grid->setRowStretch(static_cast<int>(std::size(kSpaceMouseAxes)) + 1, 1);
    tabs->addTab(speeds, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Speed")));
}

void AdvancedSettings::ShowSettings() {
    for (const auto& show : showAll_) {
        show();
    }
}

void EditAdvancedSettings(SpaceMouseController& device, QWidget* parent) {
    auto& config = device.Config();
    AdvancedSettings(parent, config).Run();
}

} // namespace

void EditSpaceMouseSettings(SpaceMouseController& device, QWidget* parent) {
    auto& config = device.Config();
    SpaceMousePanel dialog(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse Settings")), {}, parent);
    dialog.setObjectName(QStringLiteral("spaceMouseSettings"));
    dialog.setFixedWidth(420);

    auto* model = new QLabel(&dialog);
    model->setObjectName(QStringLiteral("spaceMouseModel"));
    dialog.Body().addWidget(model);
    dialog.Body().addSpacing(64);
    // The cap stands on the line under the name of the program, and moves with the real one.
    auto* cap = new SpaceMouseCap(&dialog);
    cap->setAttribute(Qt::WA_TransparentForMouseEvents);
    cap->setGeometry(250, 6, 150, 146);
    cap->raise();

    dialog.Body().addWidget(new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Speed")), &dialog));
    auto* slider = SpeedSlider(QStringLiteral("overallSpeed"), config.overallSpeed, &dialog);
    slider->setValue(SliderValue(config.overallSpeed));
    dialog.Body().addWidget(slider);
    dialog.Body().addSpacing(10);

    auto* grid = new QGridLayout();
    grid->setSpacing(12);
    const auto addWindow = [&](const char* text, const char* name, int row, int column, auto open) {
        auto* button = new QPushButton(SpaceMouseText(text), &dialog);
        button->setObjectName(QLatin1String(name));
        button->setAutoDefault(false);
        QObject::connect(button, &QPushButton::clicked, &dialog, [&device, &dialog, open]() { open(device, &dialog); });
        grid->addWidget(button, row, column);
    };
    addWindow(QT_TRANSLATE_NOOP("SpaceMouse", "Advanced Settings"), "spaceMouseAdvancedButton", 0, 0, EditAdvancedSettings);
    addWindow(QT_TRANSLATE_NOOP("SpaceMouse", "Buttons"), "spaceMouseButtonsButton", 0, 1, EditSpaceMouseButtons);
    addWindow(QT_TRANSLATE_NOOP("SpaceMouse", "Test Device"), "spaceMouseTestButton", 1, 0, TestSpaceMouse);
    dialog.Body().addLayout(grid);

    const auto showDevice = [&device, model, cap]() {
        model->setText(SpaceMouseName(device));
        cap->Show(device.Held(SpaceMouseNow()));
    };
    QTimer refresh;
    QObject::connect(&refresh, &QTimer::timeout, &dialog, showDevice);
    refresh.start(20);
    showDevice();
    dialog.exec();
    SaveSpaceMouseConfig(config);
}

} // namespace spark3d::ui::desktop
