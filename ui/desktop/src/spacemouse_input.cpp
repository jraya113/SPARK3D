#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/ui/desktop/marking_menu_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QShowEvent>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace spark3d::ui::desktop {

void DesktopWorkspace::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    RegisterSpaceMouseRawInput();
}

void DesktopWorkspace::RegisterSpaceMouseRawInput() {
#ifdef _WIN32
    if (spaceMouseRegistered_) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) {
        return;
    }
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01; // Generic Desktop Controls
    rid.usUsage = 0x08;     // Multi-axis Controller (3Dconnexion SpaceMouse family)
    rid.dwFlags = 0;        // Receive input when app has focus
    rid.hwndTarget = hwnd;
    if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        spaceMouseRegistered_ = true;
    }
#endif
}

void DesktopWorkspace::DispatchSpaceMouseCommand(const QString& commandId) {
    if (commandId == QLatin1String("ui.marking_menu") && markingMenu_ && viewport_) {
        const auto sel = viewport_->CurrentSelection();
        shell::SelectionContext ctx = shell::SelectionContext::None;
        if (sel.kind == viewport::SelectionKind::Face) ctx = shell::SelectionContext::PlanarFace;
        else if (sel.kind == viewport::SelectionKind::Edge) ctx = shell::SelectionContext::Edge;
        else if (sel.kind == viewport::SelectionKind::Body) ctx = shell::SelectionContext::SolidBody;
        const auto wb = inContextualSketch_ ? shell::WorkbenchContext::ActiveSketch
                                            : shell::WorkbenchContext::Part;
        markingMenu_->ShowAt(QCursor::pos(), ctx, wb);
        return;
    }
    if (commandId == QLatin1String("view.top") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Top);
        return;
    }
    if (commandId == QLatin1String("view.bottom") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Bottom);
        return;
    }
    if (commandId == QLatin1String("view.left") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Left);
        return;
    }
    if (commandId == QLatin1String("view.right") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Right);
        return;
    }
    if (commandId == QLatin1String("view.front") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Front);
        return;
    }
    if (commandId == QLatin1String("view.back") && viewport_) {
        viewport_->SetStandardView(viewport::StandardView::Back);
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

void DesktopWorkspace::OnShowSpaceMouseSettings() {
    QDialog dlg(this);
    dlg.setWindowTitle(tr("3Dconnexion SpaceMouse Settings"));
    dlg.resize(520, 480);
    auto* root = new QVBoxLayout(&dlg);

    auto* devLabel = new QLabel(
        tr("Detected Device: <b>%1</b><br/>Supported: SpaceMouse Wireless (USB / Receiver / Bluetooth), "
           "Compact, Pro, Pro Wireless, Enterprise, Universal Receiver")
            .arg(QString::fromLatin1(SpaceMouseController::ModelDisplayName(spaceMouse_.ActiveModel()))),
        &dlg);
    devLabel->setWordWrap(true);
    root->addWidget(devLabel);

    auto* form = new QFormLayout();
    auto& cfg = spaceMouse_.Config();

    auto* modeCombo = new QComboBox(&dlg);
    modeCombo->addItems({tr("Object Mode (Inventor default)"), tr("Camera Mode (Fly-through)")});
    modeCombo->setCurrentIndex(cfg.navigationMode == SpaceMouseNavigationMode::ObjectMode ? 0 : 1);

    auto* overallSpin = new QDoubleSpinBox(&dlg);
    overallSpin->setRange(0.1, 5.0); overallSpin->setSingleStep(0.1); overallSpin->setValue(cfg.overallSpeed);
    auto* transSpin = new QDoubleSpinBox(&dlg);
    transSpin->setRange(0.1, 5.0); transSpin->setSingleStep(0.1); transSpin->setValue(cfg.translationSpeed);
    auto* rotSpin = new QDoubleSpinBox(&dlg);
    rotSpin->setRange(0.1, 5.0); rotSpin->setSingleStep(0.1); rotSpin->setValue(cfg.rotationSpeed);
    auto* zoomSpin = new QDoubleSpinBox(&dlg);
    zoomSpin->setRange(0.1, 5.0); zoomSpin->setSingleStep(0.1); zoomSpin->setValue(cfg.zoomSpeed);
    auto* dzSpin = new QSpinBox(&dlg);
    dzSpin->setRange(0, 80); dzSpin->setValue(cfg.deadzone);

    auto* chkDom = new QCheckBox(tr("Dominant Mode (single strongest axis)"), &dlg);
    chkDom->setChecked(cfg.dominantMode);
    auto* chkPanZoom = new QCheckBox(tr("Enable Pan / Zoom"), &dlg);
    chkPanZoom->setChecked(cfg.enablePanZoom);
    auto* chkRot = new QCheckBox(tr("Enable Rotation (Tilt / Spin / Roll)"), &dlg);
    chkRot->setChecked(cfg.enableRotation);
    auto* chkLockRoll = new QCheckBox(tr("Lock Horizon (disable camera roll)"), &dlg);
    chkLockRoll->setChecked(cfg.lockHorizonRoll);

    auto* invRow = new QHBoxLayout();
    auto* chkInvX = new QCheckBox(tr("Inv X"), &dlg); chkInvX->setChecked(cfg.invertPanX);
    auto* chkInvY = new QCheckBox(tr("Inv Y"), &dlg); chkInvY->setChecked(cfg.invertPanY);
    auto* chkInvZ = new QCheckBox(tr("Inv Z"), &dlg); chkInvZ->setChecked(cfg.invertZoom);
    auto* chkInvRx = new QCheckBox(tr("Inv Rx"), &dlg); chkInvRx->setChecked(cfg.invertRx);
    auto* chkInvRy = new QCheckBox(tr("Inv Ry"), &dlg); chkInvRy->setChecked(cfg.invertRy);
    auto* chkInvRz = new QCheckBox(tr("Inv Rz"), &dlg); chkInvRz->setChecked(cfg.invertRz);
    invRow->addWidget(chkInvX); invRow->addWidget(chkInvY); invRow->addWidget(chkInvZ);
    invRow->addWidget(chkInvRx); invRow->addWidget(chkInvRy); invRow->addWidget(chkInvRz);

    form->addRow(tr("Navigation Mode:"), modeCombo);
    form->addRow(tr("Overall Speed:"), overallSpin);
    form->addRow(tr("Pan Speed:"), transSpin);
    form->addRow(tr("Rotation Speed:"), rotSpin);
    form->addRow(tr("Zoom Speed:"), zoomSpin);
    form->addRow(tr("Deadzone (counts):"), dzSpin);
    form->addRow(chkDom);
    form->addRow(chkPanZoom);
    form->addRow(chkRot);
    form->addRow(chkLockRoll);
    form->addRow(tr("Axis Inversion:"), invRow);
    root->addLayout(form);

    auto* btnTbl = new QTableWidget(&dlg);
    btnTbl->setColumnCount(3);
    btnTbl->setHorizontalHeaderLabels({tr("Bit"), tr("Hardware Button"), tr("Mapped Command")});
    btnTbl->horizontalHeader()->setStretchLastSection(true);
    btnTbl->setRowCount(static_cast<int>(cfg.buttonBindings.size()));
    int r = 0;
    for (const auto& [bit, cmdId] : cfg.buttonBindings) {
        btnTbl->setItem(r, 0, new QTableWidgetItem(QString::number(bit)));
        btnTbl->setItem(r, 1, new QTableWidgetItem(QString::fromLatin1(SpaceMouseController::DefaultButtonLabel(bit))));
        btnTbl->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(cmdId)));
        ++r;
    }
    root->addWidget(btnTbl);

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) return;
    cfg.navigationMode = modeCombo->currentIndex() == 0
                             ? SpaceMouseNavigationMode::ObjectMode
                             : SpaceMouseNavigationMode::CameraMode;
    cfg.overallSpeed = overallSpin->value();
    cfg.translationSpeed = transSpin->value();
    cfg.rotationSpeed = rotSpin->value();
    cfg.zoomSpeed = zoomSpin->value();
    cfg.deadzone = static_cast<int16_t>(dzSpin->value());
    cfg.dominantMode = chkDom->isChecked();
    cfg.enablePanZoom = chkPanZoom->isChecked();
    cfg.enableRotation = chkRot->isChecked();
    cfg.lockHorizonRoll = chkLockRoll->isChecked();
    cfg.invertPanX = chkInvX->isChecked();
    cfg.invertPanY = chkInvY->isChecked();
    cfg.invertZoom = chkInvZ->isChecked();
    cfg.invertRx = chkInvRx->isChecked();
    cfg.invertRy = chkInvRy->isChecked();
    cfg.invertRz = chkInvRz->isChecked();
    emit StatusMessage(tr("SpaceMouse settings updated."));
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
                            if (pkt.hasButtons) {
                                const auto pressed = spaceMouse_.UpdateButtons(pkt.buttonMask);
                                for (const int bit : pressed) {
                                    const auto cmd = spaceMouse_.CommandForButton(bit);
                                    if (!cmd.empty()) {
                                        DispatchSpaceMouseCommand(QString::fromStdString(cmd));
                                    }
                                }
                            }
                            if (pkt.hasTranslation || pkt.hasRotation) {
                                const auto delta = spaceMouse_.ProcessMotion(pkt);
                                if (delta.hasMotion) {
                                    if (delta.panX != 0.0 || delta.panY != 0.0) {
                                        viewport_->PanBy(delta.panX, delta.panY);
                                    }
                                    if (std::abs(delta.zoomFactor - 1.0) > 1.0e-6) {
                                        viewport_->ZoomBy(delta.zoomFactor);
                                    }
                                    if (delta.orbitAzimuthDeg != 0.0 || delta.orbitElevationDeg != 0.0) {
                                        viewport_->OrbitBy(delta.orbitAzimuthDeg, delta.orbitElevationDeg);
                                    }
                                    if (delta.rollDeg != 0.0) {
                                        viewport_->RollBy(delta.rollDeg);
                                    }
                                }
                            }
                        }
                        return true;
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
