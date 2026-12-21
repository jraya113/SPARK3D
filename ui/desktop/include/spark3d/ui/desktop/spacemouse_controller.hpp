#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// Supported 3Dconnexion SpaceMouse hardware models (starting from SpaceMouse Wireless).
enum class SpaceMouseModel {
    Unknown,
    SpaceMouseWirelessUsb,       // 0x256F:0xC62E
    SpaceMouseWirelessReceiver,  // 0x256F:0xC62F
    SpaceMouseWirelessBT,        // 0x256F:0xC638 / 0xC63A
    SpaceMouseCompact,           // 0x256F:0xC635
    SpaceMousePro,               // 0x046D:0xC62B
    SpaceMouseProWirelessUsb,    // 0x256F:0xC631
    SpaceMouseProWirelessRx,     // 0x256F:0xC632
    SpaceMouseEnterprise,        // 0x256F:0xC633
    UniversalReceiver,           // 0x256F:0xC652
    LegacySpaceDevice,           // Logitech 0x046D fallback
};

enum class SpaceMouseNavigationMode {
    ObjectMode, // Moving puck moves the CAD model relative to camera (Inventor default)
    CameraMode, // Moving puck flies the camera through the scene
};

/// Filtered 6-DOF motion delta ready to apply to the VTK viewport camera.
struct SpaceMouseMotionDelta {
    double panX = 0.0;
    double panY = 0.0;
    double zoomFactor = 1.0; // >1 zoom in, <1 zoom out
    double orbitAzimuthDeg = 0.0;
    double orbitElevationDeg = 0.0;
    double rollDeg = 0.0;
    bool hasMotion = false;
};

/// Parsed raw HID report from any 3Dconnexion SpaceMouse device.
struct SpaceMousePacket {
    bool hasTranslation = false;
    bool hasRotation = false;
    bool hasButtons = false;
    int16_t tx = 0;
    int16_t ty = 0;
    int16_t tz = 0;
    int16_t rx = 0;
    int16_t ry = 0;
    int16_t rz = 0;
    uint32_t buttonMask = 0;
};

/// User-configurable 3Dconnexion SpaceMouse behavior & button mappings.
struct SpaceMouseConfig {
    double overallSpeed = 1.0;     // 0.1 .. 5.0
    double translationSpeed = 1.0; // 0.1 .. 5.0
    double rotationSpeed = 1.0;    // 0.1 .. 5.0
    double zoomSpeed = 1.0;        // 0.1 .. 5.0
    int16_t deadzone = 8;          // 0 .. 80 raw HID counts
    double responseExponent = 1.4; // >= 1.0 (precision near center, fast at full deflection)

    bool invertPanX = false;
    bool invertPanY = false;
    bool invertZoom = false;
    bool invertRx = false;
    bool invertRy = false;
    bool invertRz = false;

    bool dominantMode = false;     // Move only along the single strongest axis
    bool enablePanZoom = true;
    bool enableRotation = true;
    bool lockHorizonRoll = false;  // Prevent accidental camera roll

    SpaceMouseNavigationMode navigationMode = SpaceMouseNavigationMode::ObjectMode;

    /// Maps SpaceMouse HID button bit index (0..31) -> SPARK3D command ID.
    std::map<int, std::string> buttonBindings;

    static SpaceMouseConfig Default();
};

/// Model-agnostic, cross-platform 3Dconnexion SpaceMouse HID packet decoder
/// and motion filter. Pure C++20 (zero OS-specific headers in this interface).
class SpaceMouseController {
public:
    explicit SpaceMouseController(SpaceMouseConfig config = SpaceMouseConfig::Default());

    /// Detects the hardware model from USB/Bluetooth Vendor ID and Product ID.
    [[nodiscard]] static SpaceMouseModel DetectModel(uint16_t vendorId, uint16_t productId) noexcept;
    [[nodiscard]] static const char* ModelDisplayName(SpaceMouseModel model) noexcept;
    [[nodiscard]] static bool Is3DconnexionVendor(uint16_t vendorId) noexcept;

    /// Decodes raw HID report bytes from any supported SpaceMouse:
    /// - Combined 13-byte 6-DOF report (ID 1): Wireless / Compact / Pro Wireless / Enterprise / BT
    /// - Split 7-byte Translation report (ID 1) + Rotation report (ID 2): wired / legacy
    /// - Button bitmask report (ID 3, 2..5 bytes): 2-button Wireless up to 31-button Enterprise
    [[nodiscard]] static bool ParseRawHidReport(
        const uint8_t* data,
        std::size_t size,
        SpaceMousePacket& outPacket) noexcept;

    /// Applies deadzone, response curve, axis inversions, Dominant Mode, lock flags,
    /// and Object/Camera mode sign rules to produce smooth camera deltas.
    [[nodiscard]] SpaceMouseMotionDelta ProcessMotion(const SpaceMousePacket& packet) const noexcept;

    /// Tracks button state transitions and returns rising-edge pressed button indices (0..31).
    [[nodiscard]] std::vector<int> UpdateButtons(uint32_t newMask);

    /// Looks up the mapped SPARK3D command ID for a SpaceMouse button index.
    [[nodiscard]] std::string CommandForButton(int buttonIndex) const;

    /// Human-readable default label for standard SpaceMouse hardware buttons.
    [[nodiscard]] static const char* DefaultButtonLabel(int buttonIndex) noexcept;

    /// Convenience helper: toggles rotation lock at runtime (mapped to Rotation Lock button).
    void ToggleRotationLock() noexcept { config_.enableRotation = !config_.enableRotation; }
    void ToggleDominantMode() noexcept { config_.dominantMode = !config_.dominantMode; }

    [[nodiscard]] SpaceMouseConfig& Config() noexcept { return config_; }
    [[nodiscard]] const SpaceMouseConfig& Config() const noexcept { return config_; }
    void SetConfig(const SpaceMouseConfig& cfg) { config_ = cfg; }

    void SetActiveModel(SpaceMouseModel model) noexcept { activeModel_ = model; }
    [[nodiscard]] SpaceMouseModel ActiveModel() const noexcept { return activeModel_; }
    [[nodiscard]] uint32_t LastButtonMask() const noexcept { return lastButtonMask_; }

private:
    SpaceMouseConfig config_;
    SpaceMouseModel activeModel_ = SpaceMouseModel::Unknown;
    uint32_t lastButtonMask_ = 0;
};

} // namespace spark3d::ui::desktop
