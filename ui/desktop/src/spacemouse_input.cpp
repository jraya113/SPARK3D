#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "render_canvas.hpp"
#include "render_page.hpp"
#include "spacemouse_axes.hpp"
#include "spacemouse_settings.hpp"

#include "spark3d/ui/desktop/marking_menu_widget.hpp"

#include <QApplication>
#include <QCursor>
#include <QEvent>
#include <QFrame>
#include <QShowEvent>
#include <QTimer>

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace spark3d::ui::desktop {

namespace {

constexpr int kStepMs = 10;

// A slow picture must not make the next step a big jump.
constexpr double kLongestStep = 0.1;

/// The 3Dconnexion driver turns the cap into a mouse wheel for programs that it has no profile for.
/// SPARK3D reads the device itself, so that wheel would move the view a second time.
class WheelOfDriver final : public QObject {
public:
    WheelOfDriver(SpaceMouseController& device, QObject* parent) : QObject(parent), device_(device) {
        qApp->installEventFilter(this);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Wheel && !device_.Motion(SpaceMouseNow()).IsNone()) {
            device_.CountWheel();
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    SpaceMouseController& device_;
};

} // namespace

void DesktopWorkspace::StartSpaceMouse() {
    spaceMouse_.SetConfig(LoadSpaceMouseConfig());
    spaceMouseTimer_ = new QTimer(this);
    spaceMouseTimer_->setObjectName(QStringLiteral("spaceMouseTimer"));
    spaceMouseTimer_->setTimerType(Qt::PreciseTimer);
    spaceMouseTimer_->setInterval(kStepMs);
    connect(spaceMouseTimer_, &QTimer::timeout, this, &DesktopWorkspace::MoveBySpaceMouse);
    new WheelOfDriver(spaceMouse_, this);
}

void DesktopWorkspace::OnSpaceMouseReport(const SpaceMousePacket& packet) {
    if (packet.hasButtons) {
        for (const int button : spaceMouse_.UpdateButtons(packet.buttonMask)) {
            if (const auto command = spaceMouse_.CommandForButton(button); !command.empty() && !spaceMouse_.IsTested()) {
                DispatchSpaceMouseCommand(QString::fromStdString(command));
            }
        }
    }
    const double now = SpaceMouseNow();
    spaceMouse_.Feed(packet, now);
    if (!spaceMouseTimer_->isActive() && !spaceMouse_.IsTested() && !spaceMouse_.Motion(now).IsNone()) {
        spaceMouseMovedAt_ = now;
        spaceMousePivotKnown_ = false;
        spaceMouseTimer_->start();
    }
}

void DesktopWorkspace::MoveBySpaceMouse() {
    const double now = SpaceMouseNow();
    const SpaceMouseMotion motion = spaceMouse_.Motion(now);
    if (motion.IsNone() || !viewport_ || spaceMouse_.IsTested()) {
        spaceMouseTimer_->stop();
        return;
    }
    const double seconds = std::clamp(now - spaceMouseMovedAt_, 0.0, kLongestStep);
    spaceMouseMovedAt_ = now;
    const auto& config = spaceMouse_.Config();

    if (drawingShown_) {
        // A sheet lies flat on the screen, so it only moves and zooms.
        const double sign = config.navigationMode == SpaceMouseNavigationMode::ObjectMode ? 1.0 : -1.0;
        const double step = sign * seconds * drawingCanvas_->height();
        drawingCanvas_->PanBy({motion.right * step, -motion.up * step});
        drawingCanvas_->ZoomAt(QPointF(drawingCanvas_->rect().center()), std::exp(sign * motion.towards * seconds));
        return;
    }

    RenderCanvas* picture = renderShown_ ? &renderPage_->Canvas() : nullptr;
    if (!picture && viewport_->IsTurning()) {
        spaceMousePivotKnown_ = false; // Pressing a button of the device also nudges its cap.
        return;
    }
    viewport::CameraState camera = picture ? picture->Camera() : viewport_->CaptureCameraState();
    if (!spaceMousePivotKnown_) {
        // It stays the same until the cap is let go, so that the model does not wobble.
        spaceMousePivotKnown_ = true;
        const QSizeF size = picture ? picture->PictureRect().size() : QSizeF(viewport_->size());
        spaceMousePivot_ = SpaceMousePivot(
            camera, size.width(), size.height(), viewport_->VisibleBox(),
            picture ? std::nullopt : viewport_->PointInMiddle());
        if (viewLock_ && !picture) {
            spaceMousePivot_ = viewLock_->at;
        }
        camera = FocusedAt(camera, spaceMousePivot_);
        if (!picture) {
            viewport_->RememberView();
            miniToolbar_->hide();
        }
    }
    const auto vertical = config.lockHorizonRoll ? std::optional(documentView_.frame.up) : std::nullopt;
    camera = MovedCamera(camera, motion, seconds, spaceMousePivot_, config.navigationMode, vertical);
    if (picture) {
        picture->SetCamera(camera);
    } else {
        viewport_->RestoreCameraState(camera);
    }
}

void DesktopWorkspace::OnShowSpaceMouseSettings() {
#ifdef _WIN32
    // Names the device before its cap is moved for the first time.
    UINT count = 0;
    GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> devices(count);
    count = devices.empty() ? 0 : GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
    for (UINT i = 0; count != static_cast<UINT>(-1) && i < count; ++i) {
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(devices[i].hDevice, RIDI_DEVICEINFO, &info, &size) != static_cast<UINT>(-1) &&
            info.dwType == RIM_TYPEHID && info.hid.usUsagePage == 0x01 && info.hid.usUsage == 0x08) {
            const auto model = SpaceMouseController::DetectModel(
                static_cast<uint16_t>(info.hid.dwVendorId), static_cast<uint16_t>(info.hid.dwProductId));
            if (model != SpaceMouseModel::Unknown) {
                spaceMouse_.SetActiveModel(model);
            }
        }
    }
#endif
    if (EditSpaceMouseSettings(spaceMouse_, this)) {
        emit StatusMessage(tr("SpaceMouse settings updated."));
    }
}

void DesktopWorkspace::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    RegisterSpaceMouseRawInput();
#ifdef SPARK3D_HAS_ASSISTANT
    if (!assistant_) {
        StartAssistantWithProgram();
    }
#endif
}

void DesktopWorkspace::RegisterSpaceMouseRawInput() {
#ifdef _WIN32
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) {
        return;
    }
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01; // Generic Desktop Controls
    rid.usUsage = 0x08;     // Multi-axis Controller (3Dconnexion SpaceMouse family)
    rid.dwFlags = 0;        // Receive input when app has focus
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid)); // Again when shown, as the window may be a new one
#endif
}

void DesktopWorkspace::DispatchSpaceMouseCommand(const QString& commandId) {
    if (commandId == QLatin1String("ui.marking_menu") && markingMenu_ && viewport_) {
        ShowMarkingMenu(QCursor::pos());
        return;
    }
    if (commandId == QLatin1String("view.top") && viewport_) {
        LookFromZone({0, 0, 1});
        return;
    }
    if (commandId == QLatin1String("view.bottom") && viewport_) {
        LookFromZone({0, 0, -1});
        return;
    }
    if (commandId == QLatin1String("view.left") && viewport_) {
        LookFromZone({-1, 0, 0});
        return;
    }
    if (commandId == QLatin1String("view.right") && viewport_) {
        LookFromZone({1, 0, 0});
        return;
    }
    if (commandId == QLatin1String("view.front") && viewport_) {
        LookFromZone({0, -1, 0});
        return;
    }
    if (commandId == QLatin1String("view.back") && viewport_) {
        LookFromZone({0, 1, 0});
        return;
    }
    if (commandId == QLatin1String("spacemouse.roll_90") && viewport_) {
        viewport_->RollBy(90.0);
        return;
    }
    if (commandId == QLatin1String("spacemouse.roll_m90") && viewport_) {
        viewport_->RollBy(-90.0);
        return;
    }
    if (commandId == QLatin1String("spacemouse.lock_rot")) {
        spaceMouse_.ToggleRotationLock();
        emit StatusMessage(spaceMouse_.Config().enableRotation
                               ? tr("SpaceMouse: Rotation unlocked.")
                               : tr("SpaceMouse: Rotation locked (Pan/Zoom only)."));
        return;
    }
    if (commandId == QLatin1String("spacemouse.dominant")) {
        spaceMouse_.ToggleDominantMode();
        emit StatusMessage(spaceMouse_.Config().dominantMode
                               ? tr("SpaceMouse: Dominant Mode ON.")
                               : tr("SpaceMouse: Dominant Mode OFF."));
        return;
    }
    ExecuteRegistryCommand(commandId);
}

bool DesktopWorkspace::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef _WIN32
    // Full 3Dconnexion SpaceMouse Raw Input handler (Usage Page 0x01 / Usage 0x08).
    // Supports SpaceMouse Wireless (USB/Receiver/BT), Compact, Pro, Pro Wireless,
    // Enterprise, and Universal Receiver (13-byte combined, 7-byte split, and 32-bit buttons).
    if (eventType == "windows_generic_MSG" && message && viewport_) {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message == WM_INPUT) {
            UINT size = 0;
            GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
            if (size >= sizeof(RAWINPUTHEADER) && size <= 1024) {
                std::vector<BYTE> buf(size);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg->lParam), RID_INPUT,
                                    buf.data(), &size, sizeof(RAWINPUTHEADER)) == size) {
                    const auto* raw = reinterpret_cast<const RAWINPUT*>(buf.data());
                    if (raw->header.dwType == RIM_TYPEHID && raw->data.hid.dwSizeHid >= 2) {
                        RID_DEVICE_INFO devInfo{};
                        devInfo.cbSize = sizeof(RID_DEVICE_INFO);
                        UINT infoSize = sizeof(devInfo);
                        if (GetRawInputDeviceInfoA(raw->header.hDevice, RIDI_DEVICEINFO, &devInfo, &infoSize) != static_cast<UINT>(-1) &&
                            devInfo.dwType == RIM_TYPEHID) {
                            const auto vid = static_cast<uint16_t>(devInfo.hid.dwVendorId);
                            const auto pid = static_cast<uint16_t>(devInfo.hid.dwProductId);
                            if (SpaceMouseController::Is3DconnexionVendor(vid)) {
                                const auto model = SpaceMouseController::DetectModel(vid, pid);
                                if (model != SpaceMouseModel::Unknown) {
                                    spaceMouse_.SetActiveModel(model);
                                }
                            } else {
                                return QMainWindow::nativeEvent(eventType, message, result);
                            }
                        }

                        const DWORD count = raw->data.hid.dwCount;
                        const DWORD stride = raw->data.hid.dwSizeHid;
                        const BYTE* base = raw->data.hid.bRawData;
                        for (DWORD i = 0; i < count; ++i) {
                            SpaceMousePacket pkt;
                            if (!SpaceMouseController::ParseRawHidReport(base + i * stride, stride, pkt)) {
                                continue;
                            }
                            OnSpaceMouseReport(pkt);
                        }
                    }
                }
            }
        }
    }
#else
    (void)eventType;
    (void)message;
    (void)result;
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

} // namespace spark3d::ui::desktop
