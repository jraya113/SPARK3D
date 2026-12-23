#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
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
    ObjectMode, // The model follows the cap, as if held in the hand (Inventor default)
    CameraMode, // The cap flies the camera through the scene
};

/// Which movement of the cap zooms. The other one moves the model up and down.
enum class SpaceMouseZoom {
    ForwardBackward,
    UpDown,
};

/// How the cap is held now, seen by someone who looks at the screen: to the right, up along the
/// screen and out of the screen towards them. Turns follow the right-hand rule around the same
/// three directions. Speeds are per second.
struct SpaceMouseMotion {
    double right = 0.0;   // In heights of the view
    double up = 0.0;      // In heights of the view
    double towards = 0.0; // Natural logarithm of the zoom
    double tilt = 0.0;    // Around the direction to the right, in radians. The far edge comes up.
    double spin = 0.0;    // Around the direction up, in radians. Counterclockwise from above.
    double roll = 0.0;    // Around the direction towards the user, in radians. The right side comes up.

    [[nodiscard]] bool IsNone() const noexcept {
        return right == 0.0 && up == 0.0 && towards == 0.0 && tilt == 0.0 && spin == 0.0 && roll == 0.0;
    }
};

/// Parsed raw HID report from any 3Dconnexion SpaceMouse device. The axes are those of the device:
/// x to the right, y towards the user and z down into the desk, with turns by the right-hand rule.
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
    int16_t deadzone = 8;          // 0 .. 80 raw HID counts
    double responseExponent = 1.4; // >= 1.0 (precision near center, fast at full deflection)

    // By the movement of the cap. The speeds are 0.1 .. 5.0 and multiply the overall speed.
    bool activeRight = true;
    bool activeForward = true;
    bool activeUp = true;
    bool activeTilt = true;
    bool activeRoll = true;
    bool activeSpin = true;
    double speedRight = 1.0;
    double speedForward = 1.0;
    double speedUp = 1.0;
    double speedTilt = 1.0;
    double speedRoll = 1.0;
    double speedSpin = 1.0;
    bool reverseRight = false;   // To the right and left
    bool reverseForward = false; // Away and towards the user
    bool reverseUp = false;      // Up and down
    bool reverseTilt = false;    // Forward and backward
    bool reverseRoll = false;    // To the side
    bool reverseSpin = false;    // Twist

    bool dominantMode = false;     // Move only along the single strongest axis
    bool enablePanZoom = true;
    bool enableRotation = true;
    bool lockHorizonRoll = false;  // Turn around the vertical of the model, and never roll

    SpaceMouseNavigationMode navigationMode = SpaceMouseNavigationMode::ObjectMode;
    SpaceMouseZoom zoomBy = SpaceMouseZoom::ForwardBackward;

    /// Maps SpaceMouse HID button bit index (0..31) -> SPARK3D command ID.
    std::map<int, std::string> buttonBindings;

    static SpaceMouseConfig Default();
};

/// Model-agnostic, cross-platform 3Dconnexion SpaceMouse HID packet decoder
/// and motion filter. No operating system headers and no Qt.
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

    /// Remembers how the cap is held. The device repeats its reports until the cap is let go, and
    /// some models send movements and turns in reports of their own. `now` is in seconds.
    void Feed(const SpaceMousePacket& packet, double now) noexcept;
    /// The cap was let go, or its reports no longer reach the program.
    void Release() noexcept { held_ = {}; }
    /// How the cap was held in the last reports, or zeros when they stopped coming.
    [[nodiscard]] SpaceMousePacket Held(double now) const noexcept;
    /// What the cap asks for now, after the settings. It does not depend on how often the device
    /// reports, so it has to be multiplied by the time that has passed.
    [[nodiscard]] SpaceMouseMotion Motion(double now) const noexcept;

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
    /// How many buttons this model has, or 2 when that is not certain.
    [[nodiscard]] static int ButtonCount(SpaceMouseModel model) noexcept;

    // --- For the window that tests the device ---
    /// While it is tested, it neither moves the view nor runs commands.
    void SetTested(bool on) noexcept { tested_ = on; }
    [[nodiscard]] bool IsTested() const noexcept { return tested_; }
    /// Counts all reports of movements since the program started.
    [[nodiscard]] uint64_t ReportCount() const noexcept { return reports_; }
    /// Counts the mouse wheel events that came while the cap was held, and were left out.
    void CountWheel() noexcept { ++wheels_; }
    [[nodiscard]] uint64_t WheelCount() const noexcept { return wheels_; }

private:
    SpaceMouseConfig config_;
    SpaceMouseModel activeModel_ = SpaceMouseModel::Unknown;
    uint32_t lastButtonMask_ = 0;
    SpaceMousePacket held_;
    double heldSince_ = 0.0;    // When the last report came
    bool splitReports_ = false; // Movements and turns come in reports of their own
    bool tested_ = false;
    uint64_t reports_ = 0;
    uint64_t wheels_ = 0;
};

/// The point that the model turns around: its middle while all of it can be seen, otherwise what is
/// in the middle of the view. `inMiddle` is the place on the model there, if there is one.
[[nodiscard]] kernel::Vec3 SpaceMousePivot(
    const viewport::CameraState& camera, double width, double height, const std::optional<kernel::BoundingBox>& model,
    const std::optional<kernel::Vec3>& inMiddle);

/// The camera with the point it looks at moved to the depth of `at`, so that zooming in gets there.
/// The picture stays the same.
[[nodiscard]] viewport::CameraState FocusedAt(const viewport::CameraState& camera, const kernel::Vec3& at);

/// The camera after the cap was held like this for some seconds. With `vertical`, the view turns
/// around that direction of the model instead of rolling.
[[nodiscard]] viewport::CameraState MovedCamera(
    const viewport::CameraState& camera, const SpaceMouseMotion& motion, double seconds, const kernel::Vec3& pivot,
    SpaceMouseNavigationMode mode, const std::optional<kernel::Vec3>& vertical = std::nullopt);

} // namespace spark3d::ui::desktop
