#include "spark3d/ui/desktop/spacemouse_controller.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr uint16_t kVendor3Dconnexion = 0x256F;
constexpr uint16_t kVendorLogitech = 0x046D;

constexpr double kFullScaleCounts = 350.0;

int16_t ReadInt16LE(const uint8_t* p) noexcept {
    const uint16_t u = static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    return static_cast<int16_t>(u);
}

double FilterAxis(int16_t raw, int16_t deadzone, double exponent, bool invert) noexcept {
    const double absRaw = std::abs(static_cast<double>(raw));
    if (absRaw <= static_cast<double>(deadzone)) {
        return 0.0;
    }
    const double effective = (absRaw - static_cast<double>(deadzone)) /
                             std::max(1.0, kFullScaleCounts - static_cast<double>(deadzone));
    const double clamped = std::min(1.0, effective);
    const double curved = std::pow(clamped, std::max(1.0, exponent));
    const double signedVal = (raw >= 0) ? curved : -curved;
    return invert ? -signedVal : signedVal;
}

} // namespace

SpaceMouseConfig SpaceMouseConfig::Default() {
    SpaceMouseConfig c;
    // Standard 3Dconnexion hardware button defaults compatible across Wireless, Compact,
    // Pro, Pro Wireless, and Enterprise models.
    c.buttonBindings = {
        {0, "ui.marking_menu"},      // Left button (Wireless/Compact) / Menu
        {1, "view.fit_all"},         // Right button (Wireless/Compact) / Fit
        {2, "view.top"},             // Top view (Pro / Enterprise)
        {3, "view.left"},            // Left view
        {4, "view.right"},           // Right view
        {5, "view.front"},           // Front view
        {6, "view.back"},            // Back view
        {7, "view.bottom"},          // Bottom view
        {8, "spacemouse.roll_90"},   // Roll +90 deg
        {9, "spacemouse.roll_m90"},  // Roll -90 deg
        {10, "view.iso"},            // Isometric Home
        {11, "spacemouse.lock_rot"}, // Rotation On/Off
        {12, "file.save"},           // Key 1
        {13, "edit.undo"},           // Key 2
        {14, "edit.redo"},           // Key 3
        {15, "model.extrude"},       // Key 4
        {16, "model.fillet"},        // Key 5
        {17, "model.chamfer"},       // Key 6
        {18, "model.hole"},          // Key 7
        {19, "model.shell"},         // Key 8
        {20, "sketch.on_face"},      // Key 9
        {21, "sketch.finish"},       // Key 10
        {22, "spacemouse.dominant"}, // Key 11 / Dominant Mode toggle
        {23, "ui.toggle_mode"},      // Key 12 / Desktop <-> Tablet switch
    };
    return c;
}

SpaceMouseController::SpaceMouseController(SpaceMouseConfig config)
    : config_(std::move(config)) {}

bool SpaceMouseController::Is3DconnexionVendor(uint16_t vendorId) noexcept {
    return vendorId == kVendor3Dconnexion || vendorId == kVendorLogitech;
}

SpaceMouseModel SpaceMouseController::DetectModel(uint16_t vendorId, uint16_t productId) noexcept {
    if (vendorId == kVendor3Dconnexion) {
        switch (productId) {
        case 0xC62E: return SpaceMouseModel::SpaceMouseWirelessUsb;
        case 0xC62F: return SpaceMouseModel::SpaceMouseWirelessReceiver;
        case 0xC638:
        case 0xC63A: return SpaceMouseModel::SpaceMouseWirelessBT;
        case 0xC635: return SpaceMouseModel::SpaceMouseCompact;
        case 0xC631: return SpaceMouseModel::SpaceMouseProWirelessUsb;
        case 0xC632: return SpaceMouseModel::SpaceMouseProWirelessRx;
        case 0xC633: return SpaceMouseModel::SpaceMouseEnterprise;
        case 0xC652: return SpaceMouseModel::UniversalReceiver;
        default:     return SpaceMouseModel::Unknown;
        }
    }
    if (vendorId == kVendorLogitech) {
        if (productId == 0xC62B) return SpaceMouseModel::SpaceMousePro;
        if (productId == 0xC626 || productId == 0xC627 || productId == 0xC628 ||
            productId == 0xC629) {
            return SpaceMouseModel::LegacySpaceDevice;
        }
    }
    return SpaceMouseModel::Unknown;
}

const char* SpaceMouseController::ModelDisplayName(SpaceMouseModel model) noexcept {
    switch (model) {
    case SpaceMouseModel::SpaceMouseWirelessUsb:      return "SpaceMouse Wireless (USB)";
    case SpaceMouseModel::SpaceMouseWirelessReceiver: return "SpaceMouse Wireless (Receiver)";
    case SpaceMouseModel::SpaceMouseWirelessBT:       return "SpaceMouse Wireless (Bluetooth)";
    case SpaceMouseModel::SpaceMouseCompact:          return "SpaceMouse Compact";
    case SpaceMouseModel::SpaceMousePro:              return "SpaceMouse Pro";
    case SpaceMouseModel::SpaceMouseProWirelessUsb:   return "SpaceMouse Pro Wireless (USB)";
    case SpaceMouseModel::SpaceMouseProWirelessRx:    return "SpaceMouse Pro Wireless (Receiver)";
    case SpaceMouseModel::SpaceMouseEnterprise:       return "SpaceMouse Enterprise";
    case SpaceMouseModel::UniversalReceiver:          return "3Dconnexion Universal Receiver";
    case SpaceMouseModel::LegacySpaceDevice:          return "Legacy 3Dconnexion Device";
    case SpaceMouseModel::Unknown:
    default:                                          return "No SpaceMouse Detected";
    }
}

bool SpaceMouseController::ParseRawHidReport(
    const uint8_t* data,
    std::size_t size,
    SpaceMousePacket& outPacket) noexcept {
    outPacket = {};
    if (!data || size < 2) {
        return false;
    }
    const uint8_t reportId = data[0];

    if (reportId == 1 && size >= 13) {
        // Combined 6-DOF report used by SpaceMouse Wireless / Compact / Pro Wireless /
        // Enterprise / Bluetooth / Universal Receiver.
        outPacket.hasTranslation = true;
        outPacket.hasRotation = true;
        outPacket.tx = ReadInt16LE(data + 1);
        outPacket.ty = ReadInt16LE(data + 3);
        outPacket.tz = ReadInt16LE(data + 5);
        outPacket.rx = ReadInt16LE(data + 7);
        outPacket.ry = ReadInt16LE(data + 9);
        outPacket.rz = ReadInt16LE(data + 11);
        return true;
    }
    if (reportId == 1 && size >= 7) {
        // Split translation report (wired / legacy devices).
        outPacket.hasTranslation = true;
        outPacket.tx = ReadInt16LE(data + 1);
        outPacket.ty = ReadInt16LE(data + 3);
        outPacket.tz = ReadInt16LE(data + 5);
        return true;
    }
    if (reportId == 2 && size >= 7) {
        // Split rotation report (wired / legacy devices).
        outPacket.hasRotation = true;
        outPacket.rx = ReadInt16LE(data + 1);
        outPacket.ry = ReadInt16LE(data + 3);
        outPacket.rz = ReadInt16LE(data + 5);
        return true;
    }
    if (reportId == 3 && size >= 2) {
        // Button bitmask report (2..32 buttons).
        uint32_t mask = 0;
        const std::size_t bytes = std::min<std::size_t>(4, size - 1);
        for (std::size_t i = 0; i < bytes; ++i) {
            mask |= (static_cast<uint32_t>(data[1 + i]) << (i * 8));
        }
        outPacket.hasButtons = true;
        outPacket.buttonMask = mask;
        return true;
    }
    return false;
}

SpaceMouseMotionDelta SpaceMouseController::ProcessMotion(const SpaceMousePacket& packet) const noexcept {
    SpaceMouseMotionDelta delta;
    if (!packet.hasTranslation && !packet.hasRotation) {
        return delta;
    }

    std::array<double, 6> axes = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    if (packet.hasTranslation && config_.enablePanZoom) {
        axes[0] = FilterAxis(packet.tx, config_.deadzone, config_.responseExponent, config_.invertPanX);
        axes[1] = FilterAxis(packet.ty, config_.deadzone, config_.responseExponent, config_.invertPanY);
        axes[2] = FilterAxis(packet.tz, config_.deadzone, config_.responseExponent, config_.invertZoom);
    }
    if (packet.hasRotation && config_.enableRotation) {
        axes[3] = FilterAxis(packet.rx, config_.deadzone, config_.responseExponent, config_.invertRx);
        axes[4] = FilterAxis(packet.ry, config_.deadzone, config_.responseExponent, config_.invertRy);
        axes[5] = config_.lockHorizonRoll
                      ? 0.0
                      : FilterAxis(packet.rz, config_.deadzone, config_.responseExponent, config_.invertRz);
    }

    if (config_.dominantMode) {
        std::size_t maxIdx = 0;
        double maxMag = std::abs(axes[0]);
        for (std::size_t i = 1; i < axes.size(); ++i) {
            const double m = std::abs(axes[i]);
            if (m > maxMag) {
                maxMag = m;
                maxIdx = i;
            }
        }
        if (maxMag > 0.0) {
            for (std::size_t i = 0; i < axes.size(); ++i) {
                if (i != maxIdx) {
                    axes[i] = 0.0;
                }
            }
        }
    }

    const double modeSign = (config_.navigationMode == SpaceMouseNavigationMode::ObjectMode) ? 1.0 : -1.0;
    const double panScale = 12.0 * config_.overallSpeed * config_.translationSpeed * modeSign;
    const double rotScale = 5.0 * config_.overallSpeed * config_.rotationSpeed * modeSign;
    const double zoomScale = 0.08 * config_.overallSpeed * config_.zoomSpeed * modeSign;

    delta.panX = axes[0] * panScale;
    delta.panY = -axes[1] * panScale;
    delta.zoomFactor = std::clamp(1.0 + axes[2] * zoomScale, 0.75, 1.35);
    delta.orbitElevationDeg = axes[3] * rotScale;
    delta.orbitAzimuthDeg = axes[4] * rotScale;
    delta.rollDeg = axes[5] * rotScale;

    delta.hasMotion = (delta.panX != 0.0) || (delta.panY != 0.0) ||
                      (std::abs(delta.zoomFactor - 1.0) > 1.0e-6) ||
                      (delta.orbitAzimuthDeg != 0.0) ||
                      (delta.orbitElevationDeg != 0.0) ||
                      (delta.rollDeg != 0.0);
    return delta;
}

std::vector<int> SpaceMouseController::UpdateButtons(uint32_t newMask) {
    std::vector<int> pressed;
    const uint32_t rising = newMask & (~lastButtonMask_);
    lastButtonMask_ = newMask;
    if (rising == 0) {
        return pressed;
    }
    for (int bit = 0; bit < 32; ++bit) {
        if ((rising & (1u << bit)) != 0u) {
            pressed.push_back(bit);
        }
    }
    return pressed;
}

std::string SpaceMouseController::CommandForButton(int buttonIndex) const {
    const auto it = config_.buttonBindings.find(buttonIndex);
    return (it == config_.buttonBindings.end()) ? std::string{} : it->second;
}

const char* SpaceMouseController::DefaultButtonLabel(int buttonIndex) noexcept {
    switch (buttonIndex) {
    case 0:  return "Button 1 / Menu";
    case 1:  return "Button 2 / Fit";
    case 2:  return "Top View";
    case 3:  return "Left View";
    case 4:  return "Right View";
    case 5:  return "Front View";
    case 6:  return "Back View";
    case 7:  return "Bottom View";
    case 8:  return "Roll +90°";
    case 9:  return "Roll -90°";
    case 10: return "Isometric Home";
    case 11: return "Rotation Lock";
    case 12: return "Func Key 1";
    case 13: return "Func Key 2";
    case 14: return "Func Key 3";
    case 15: return "Func Key 4";
    case 16: return "Func Key 5";
    case 17: return "Func Key 6";
    case 18: return "Func Key 7";
    case 19: return "Func Key 8";
    case 20: return "Func Key 9";
    case 21: return "Func Key 10";
    case 22: return "Func Key 11 / Dominant";
    case 23: return "Func Key 12 / Mode";
    default: return "Aux Button";
    }
}

} // namespace spark3d::ui::desktop
