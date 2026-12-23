#include "spark3d/ui/desktop/spacemouse_controller.hpp"

#include "spark3d/viewport/camera_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::ui::desktop {

namespace {

constexpr uint16_t kVendor3Dconnexion = 0x256F;
constexpr uint16_t kVendorLogitech = 0x046D;

constexpr double kFullScaleCounts = 350.0;

// Speeds with the cap pushed all the way.
constexpr double kPanSpeed = 1.2;  // Heights of the view per second
constexpr double kTurnSpeed = 3.0; // Radians per second
constexpr double kZoomSpeed = 1.6; // Natural logarithm of the zoom per second

// A held cap reports about every 10 ms. After this many seconds without a report, it was let go or
// the device is gone.
constexpr double kReportsStopped = 0.25;

using kernel::Vec3;

Vec3 ToVec(const std::array<double, 3>& a) {
    return {a[0], a[1], a[2]};
}

Vec3 Plus(const Vec3& a, const Vec3& b, double factor = 1.0) {
    return {a.x + factor * b.x, a.y + factor * b.y, a.z + factor * b.z};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

void Shift(viewport::CameraState& camera, const Vec3& by) {
    const Vec3 position = Plus(ToVec(camera.position), by);
    const Vec3 focal = Plus(ToVec(camera.focalPoint), by);
    camera.position = {position.x, position.y, position.z};
    camera.focalPoint = {focal.x, focal.y, focal.z};
}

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

int SpaceMouseController::ButtonCount(SpaceMouseModel model) noexcept {
    switch (model) {
    case SpaceMouseModel::SpaceMousePro:
    case SpaceMouseModel::SpaceMouseProWirelessUsb:
    case SpaceMouseModel::SpaceMouseProWirelessRx: return 15;
    case SpaceMouseModel::SpaceMouseEnterprise: return 31;
    default: return 2;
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

void SpaceMouseController::Feed(const SpaceMousePacket& packet, double now) noexcept {
    if (now - heldSince_ > kReportsStopped) {
        Release();
    }
    if (packet.hasTranslation) {
        held_.hasTranslation = true;
        held_.tx = packet.tx;
        held_.ty = packet.ty;
        held_.tz = packet.tz;
    }
    // Windows pads short reports of some models to the length of the longest, so a report with only
    // movements can look as if it had turns, all zero.
    splitReports_ = splitReports_ || (packet.hasRotation && !packet.hasTranslation);
    if (packet.hasRotation && !(splitReports_ && packet.hasTranslation)) {
        held_.hasRotation = true;
        held_.rx = packet.rx;
        held_.ry = packet.ry;
        held_.rz = packet.rz;
    }
    if (packet.hasTranslation || packet.hasRotation) {
        heldSince_ = now;
        ++reports_;
    }
}

SpaceMousePacket SpaceMouseController::Held(double now) const noexcept {
    return now - heldSince_ > kReportsStopped ? SpaceMousePacket{} : held_;
}

SpaceMouseMotion SpaceMouseController::Motion(double now) const noexcept {
    const SpaceMousePacket held = Held(now);
    const auto filtered = [this](bool active, int16_t raw, bool reverse) {
        return active ? FilterAxis(raw, config_.deadzone, config_.responseExponent, reverse) : 0.0;
    };
    // In the order of the report. The device counts movements towards the user and down as positive.
    std::array<double, 6> axes{};
    if (config_.enablePanZoom) {
        axes[0] = filtered(config_.activeRight, held.tx, config_.reverseRight);
        axes[1] = filtered(config_.activeForward, held.ty, config_.reverseForward);
        axes[2] = filtered(config_.activeUp, held.tz, config_.reverseUp);
    }
    if (config_.enableRotation) {
        axes[3] = filtered(config_.activeTilt, held.rx, config_.reverseTilt);
        axes[4] = config_.lockHorizonRoll ? 0.0 : filtered(config_.activeRoll, held.ry, config_.reverseRoll);
        axes[5] = filtered(config_.activeSpin, held.rz, config_.reverseSpin);
    }
    if (config_.dominantMode) {
        const auto strongest = std::max_element(
            axes.begin(), axes.end(), [](double a, double b) { return std::abs(a) < std::abs(b); });
        const double value = *strongest;
        const auto index = strongest - axes.begin();
        axes.fill(0.0);
        axes[static_cast<std::size_t>(index)] = value;
    }
    const std::array speeds{config_.speedRight, config_.speedForward, config_.speedUp,
                            config_.speedTilt,  config_.speedRoll,    config_.speedSpin};
    for (std::size_t i = 0; i < axes.size(); ++i) {
        axes[i] *= config_.overallSpeed * speeds[i];
    }

    const double towardsUser = axes[1];
    const double upwards = -axes[2];
    const bool lifts = config_.zoomBy == SpaceMouseZoom::UpDown;
    SpaceMouseMotion motion;
    motion.right = kPanSpeed * axes[0];
    motion.up = kPanSpeed * (lifts ? -towardsUser : upwards);
    motion.towards = kZoomSpeed * (lifts ? upwards : towardsUser);
    motion.tilt = kTurnSpeed * axes[3];
    motion.roll = kTurnSpeed * axes[4];
    motion.spin = -kTurnSpeed * axes[5];
    return motion;
}

Vec3 SpaceMousePivot(
    const viewport::CameraState& camera, double width, double height, const std::optional<kernel::BoundingBox>& model,
    const std::optional<Vec3>& inMiddle) {
    const viewport::CameraAxes axes = viewport::AxesOf(camera);
    const Vec3 focal = ToVec(camera.focalPoint);
    if (!model) {
        return inMiddle.value_or(focal);
    }
    const Vec3 middle{0.5 * (model->min.x + model->max.x), 0.5 * (model->min.y + model->max.y),
                      0.5 * (model->min.z + model->max.z)};
    bool allInView = true;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3 at{(corner & 1) ? model->max.x : model->min.x, (corner & 2) ? model->max.y : model->min.y,
                      (corner & 4) ? model->max.z : model->min.z};
        const auto seen = viewport::ProjectToScreen(camera, width, height, at);
        allInView = allInView && seen && seen->x >= 0.0 && seen->x <= width && seen->y >= 0.0 && seen->y <= height;
    }
    if (allInView) {
        return middle;
    }
    if (inMiddle) {
        return *inMiddle;
    }
    // Nothing is there: on the line of sight, as far away as the model. Not behind the camera.
    const double depth = Dot(Plus(middle, ToVec(camera.position), -1.0), axes.forward);
    return depth > 0.0 ? Plus(ToVec(camera.position), axes.forward, depth) : focal;
}

viewport::CameraState FocusedAt(const viewport::CameraState& camera, const Vec3& at) {
    const Vec3 forward = viewport::AxesOf(camera).forward;
    const double depth = Dot(Plus(at, ToVec(camera.position), -1.0), forward);
    if (camera.parallelProjection || depth <= 1.0e-6) {
        return camera;
    }
    viewport::CameraState out = camera;
    const Vec3 focal = Plus(ToVec(camera.position), forward, depth);
    out.focalPoint = {focal.x, focal.y, focal.z};
    return out;
}

viewport::CameraState MovedCamera(
    const viewport::CameraState& camera, const SpaceMouseMotion& motion, double seconds, const Vec3& pivot,
    SpaceMouseNavigationMode mode, const std::optional<Vec3>& vertical) {
    const bool holdsModel = mode == SpaceMouseNavigationMode::ObjectMode;
    // Moving the model one way is moving the camera the other way.
    const double sign = holdsModel ? -1.0 : 1.0;
    viewport::CameraState out = camera;

    const viewport::CameraAxes axes = viewport::AxesOf(camera);
    Vec3 spinAxis = axes.up;
    if (vertical) {
        spinAxis = Dot(*vertical, axes.up) < 0.0 ? Vec3{-vertical->x, -vertical->y, -vertical->z} : *vertical;
    }
    Vec3 turn = Plus(Plus({}, axes.right, motion.tilt), spinAxis, motion.spin);
    turn = Plus(turn, axes.forward, -motion.roll);
    if (const double speed = std::sqrt(Dot(turn, turn)); speed > 0.0) {
        const Vec3 around = holdsModel || camera.parallelProjection ? pivot : ToVec(camera.position);
        out = viewport::OrbitedCamera(out, around, turn, sign * speed * seconds);
    }

    const viewport::CameraAxes turned = viewport::AxesOf(out);
    double visible = viewport::ModelPerPixel(out, 1.0, pivot); // Height of the view at the pivot
    if (visible <= 0.0) {
        visible = viewport::ModelPerPixel(out, 1.0, ToVec(out.focalPoint));
    }
    const Vec3 across = Plus(Plus({}, turned.right, motion.right), turned.up, motion.up);
    Shift(out, Plus({}, across, sign * visible * seconds));

    const double closer = -sign * motion.towards * seconds;
    if (out.parallelProjection) {
        out.parallelScale *= std::exp(-closer);
    } else if (holdsModel) {
        const Vec3 focal = ToVec(out.focalPoint);
        const Vec3 position = Plus(focal, Plus(ToVec(out.position), focal, -1.0), std::exp(-closer));
        out.position = {position.x, position.y, position.z};
    } else {
        Shift(out, Plus({}, turned.forward, closer * visible));
    }
    return out;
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
