#include "spark3d/ui/desktop/spacemouse_controller.hpp"

#include "spark3d/viewport/camera_math.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace desktop = spark3d::ui::desktop;
namespace view = spark3d::viewport;
using spark3d::kernel::BoundingBox;
using spark3d::kernel::Vec3;
using spark3d::viewport::CameraState;
using spark3d::viewport::ScreenPoint;
using spark3d::ui::desktop::SpaceMouseConfig;
using spark3d::ui::desktop::SpaceMouseController;
using spark3d::ui::desktop::SpaceMouseModel;
using spark3d::ui::desktop::SpaceMouseNavigationMode;
using spark3d::ui::desktop::SpaceMousePacket;
using spark3d::ui::desktop::SpaceMouseZoom;

namespace {

void WriteI16LE(uint8_t* p, int16_t v) {
    const auto u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u & 0xFFu);
    p[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
}

} // namespace

TEST(SpaceMouseTest, DetectsAllModelsStartingFromWireless) {
    EXPECT_TRUE(SpaceMouseController::Is3DconnexionVendor(0x256F));
    EXPECT_TRUE(SpaceMouseController::Is3DconnexionVendor(0x046D));
    EXPECT_FALSE(SpaceMouseController::Is3DconnexionVendor(0x1234));

    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC62E), SpaceMouseModel::SpaceMouseWirelessUsb);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC62F), SpaceMouseModel::SpaceMouseWirelessReceiver);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC638), SpaceMouseModel::SpaceMouseWirelessBT);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC63A), SpaceMouseModel::SpaceMouseWirelessBT);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC635), SpaceMouseModel::SpaceMouseCompact);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x046D, 0xC62B), SpaceMouseModel::SpaceMousePro);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC631), SpaceMouseModel::SpaceMouseProWirelessUsb);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC632), SpaceMouseModel::SpaceMouseProWirelessRx);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC633), SpaceMouseModel::SpaceMouseEnterprise);
    EXPECT_EQ(SpaceMouseController::DetectModel(0x256F, 0xC652), SpaceMouseModel::UniversalReceiver);
}

TEST(SpaceMouseTest, ParsesCombined13ByteAndSplit7ByteAndButtonReports) {
    // Combined 13-byte 6-DOF report (Wireless / Compact / Pro Wireless / Enterprise / BT)
    std::array<uint8_t, 13> combined{};
    combined[0] = 1;
    WriteI16LE(&combined[1], 100);
    WriteI16LE(&combined[3], -200);
    WriteI16LE(&combined[5], 300);
    WriteI16LE(&combined[7], -50);
    WriteI16LE(&combined[9], 75);
    WriteI16LE(&combined[11], -125);
    SpaceMousePacket pkt;
    ASSERT_TRUE(SpaceMouseController::ParseRawHidReport(combined.data(), combined.size(), pkt));
    EXPECT_TRUE(pkt.hasTranslation);
    EXPECT_TRUE(pkt.hasRotation);
    EXPECT_EQ(pkt.tx, 100);
    EXPECT_EQ(pkt.ty, -200);
    EXPECT_EQ(pkt.tz, 300);
    EXPECT_EQ(pkt.rx, -50);
    EXPECT_EQ(pkt.ry, 75);
    EXPECT_EQ(pkt.rz, -125);

    // Split 7-byte translation report
    std::array<uint8_t, 7> trans{};
    trans[0] = 1;
    WriteI16LE(&trans[1], 12);
    WriteI16LE(&trans[3], -34);
    WriteI16LE(&trans[5], 56);
    ASSERT_TRUE(SpaceMouseController::ParseRawHidReport(trans.data(), trans.size(), pkt));
    EXPECT_TRUE(pkt.hasTranslation);
    EXPECT_FALSE(pkt.hasRotation);
    EXPECT_EQ(pkt.tx, 12);
    EXPECT_EQ(pkt.ty, -34);
    EXPECT_EQ(pkt.tz, 56);

    // Split 7-byte rotation report
    std::array<uint8_t, 7> rot{};
    rot[0] = 2;
    WriteI16LE(&rot[1], -11);
    WriteI16LE(&rot[3], 22);
    WriteI16LE(&rot[5], -33);
    ASSERT_TRUE(SpaceMouseController::ParseRawHidReport(rot.data(), rot.size(), pkt));
    EXPECT_FALSE(pkt.hasTranslation);
    EXPECT_TRUE(pkt.hasRotation);
    EXPECT_EQ(pkt.rx, -11);
    EXPECT_EQ(pkt.ry, 22);
    EXPECT_EQ(pkt.rz, -33);

    // Button bitmask report (bits 0, 1, 13, 23)
    const uint32_t expectedMask = (1u << 0) | (1u << 1) | (1u << 13) | (1u << 23);
    std::array<uint8_t, 5> btns{};
    btns[0] = 3;
    btns[1] = static_cast<uint8_t>(expectedMask & 0xFFu);
    btns[2] = static_cast<uint8_t>((expectedMask >> 8) & 0xFFu);
    btns[3] = static_cast<uint8_t>((expectedMask >> 16) & 0xFFu);
    btns[4] = static_cast<uint8_t>((expectedMask >> 24) & 0xFFu);
    ASSERT_TRUE(SpaceMouseController::ParseRawHidReport(btns.data(), btns.size(), pkt));
    EXPECT_TRUE(pkt.hasButtons);
    EXPECT_EQ(pkt.buttonMask, expectedMask);
}

namespace {

constexpr int16_t kFull = 350;

SpaceMousePacket Packet(int tx, int ty, int tz, int rx = 0, int ry = 0, int rz = 0) {
    SpaceMousePacket packet;
    packet.hasTranslation = true;
    packet.hasRotation = true;
    packet.tx = static_cast<int16_t>(tx);
    packet.ty = static_cast<int16_t>(ty);
    packet.tz = static_cast<int16_t>(tz);
    packet.rx = static_cast<int16_t>(rx);
    packet.ry = static_cast<int16_t>(ry);
    packet.rz = static_cast<int16_t>(rz);
    return packet;
}

/// Looks along +y at the origin, from the front of the model, with z up.
CameraState FrontCamera(bool flat = false) {
    CameraState camera;
    camera.position = {0.0, -200.0, 0.0};
    camera.focalPoint = {0.0, 0.0, 0.0};
    camera.viewUp = {0.0, 0.0, 1.0};
    camera.parallelProjection = flat;
    return camera;
}

/// How far a point of the model moves on a 800 x 800 screen, to the right and up, while the cap is
/// held like this for a tenth of a second.
ScreenPoint Moved(const SpaceMouseController& device, const Vec3& point, bool flat = false) {
    const CameraState before = FrontCamera(flat);
    const CameraState after =
        desktop::MovedCamera(before, device.Motion(0.0), 0.1, {}, device.Config().navigationMode);
    const auto from = view::ProjectToScreen(before, 800, 800, point);
    const auto to = view::ProjectToScreen(after, 800, 800, point);
    EXPECT_TRUE(from && to);
    return {to->x - from->x, from->y - to->y};
}

constexpr Vec3 kMiddle{0, 0, 0};
constexpr Vec3 kRightSide{10, 0, 0};
constexpr Vec3 kTopSide{0, 0, 10};
constexpr Vec3 kNearSide{0, -10, 0}; // Towards the viewer

} // namespace

TEST(SpaceMouseTest, TheModelMovesTheWayTheCapIsPushed) {
    for (const bool flat : {false, true}) {
        SpaceMouseController device;
        device.Feed(Packet(kFull, 0, 0), 0.0); // Right
        EXPECT_GT(Moved(device, kMiddle, flat).x, 50.0);
        EXPECT_NEAR(Moved(device, kMiddle, flat).y, 0.0, 1e-6);

        device.Feed(Packet(0, 0, -kFull), 0.0); // Up: the device counts down as positive
        EXPECT_GT(Moved(device, kMiddle, flat).y, 50.0);
        EXPECT_NEAR(Moved(device, kMiddle, flat).x, 0.0, 1e-6);

        device.Feed(Packet(0, kFull, 0), 0.0); // Towards the user: closer, so bigger
        EXPECT_GT(Moved(device, kRightSide, flat).x, 1.0);
        EXPECT_NEAR(Moved(device, kMiddle, flat).y, 0.0, 1e-6);
        device.Feed(Packet(0, -kFull, 0), 0.0);
        EXPECT_LT(Moved(device, kRightSide, flat).x, -1.0);
    }
}

TEST(SpaceMouseTest, TheModelTurnsTheWayTheCapIsTurned) {
    for (const bool flat : {false, true}) {
        SpaceMouseController device;
        device.Feed(Packet(0, 0, 0, 0, 0, kFull), 0.0); // Twist clockwise, seen from above
        EXPECT_LT(Moved(device, kNearSide, flat).x, -1.0);
        EXPECT_NEAR(Moved(device, kTopSide, flat).x, 0.0, 1e-6);
        EXPECT_NEAR(Moved(device, kTopSide, flat).y, 0.0, 1e-6);

        device.Feed(Packet(0, 0, 0, kFull), 0.0); // Tilt towards the user: the near side goes down
        EXPECT_LT(Moved(device, kNearSide, flat).y, -1.0);
        EXPECT_NEAR(Moved(device, kRightSide, flat).y, 0.0, 1e-6);

        device.Feed(Packet(0, 0, 0, 0, kFull), 0.0); // Tilt to the left: the right side comes up
        EXPECT_GT(Moved(device, kRightSide, flat).y, 1.0);
        EXPECT_LT(Moved(device, kTopSide, flat).x, -1.0);
        EXPECT_NEAR(Moved(device, kNearSide, flat).x, 0.0, 1e-6);
    }
}

TEST(SpaceMouseTest, DirectionsFollowTheViewAndNotTheModel) {
    // From above, a twist still turns around the vertical of the screen.
    CameraState above;
    above.position = {0.0, 0.0, 200.0};
    above.viewUp = {0.0, 1.0, 0.0};
    SpaceMouseController device;
    device.Feed(Packet(0, 0, 0, 0, 0, kFull), 0.0);
    const auto mode = SpaceMouseNavigationMode::ObjectMode;
    const CameraState turned = desktop::MovedCamera(above, device.Motion(0.0), 0.1, {}, mode);
    EXPECT_NEAR(turned.viewUp[1], 1.0, 1e-9);
    EXPECT_GT(std::abs(turned.position[0]), 1.0);
    // With the horizon locked, it turns around the vertical of the model.
    const CameraState locked = desktop::MovedCamera(above, device.Motion(0.0), 0.1, {}, mode, Vec3{0, 0, 1});
    EXPECT_NEAR(locked.position[2], 200.0, 1e-9);
    EXPECT_LT(locked.viewUp[1], 0.999);
}

TEST(SpaceMouseTest, TheSpeedDoesNotDependOnTheNumberOfReports) {
    const auto after = [](int steps, bool split) {
        SpaceMouseController device;
        CameraState camera = FrontCamera();
        for (int i = 0; i < steps; ++i) {
            const double now = static_cast<double>(i) / steps;
            SpaceMousePacket packet = Packet(0, 0, 0, 0, 0, 200);
            if (split) {
                (i % 2 ? packet.hasTranslation : packet.hasRotation) = false;
            }
            device.Feed(packet, now);
            camera = desktop::MovedCamera(
                camera, device.Motion(now), 1.0 / steps, {}, SpaceMouseNavigationMode::ObjectMode);
        }
        return camera;
    };
    const CameraState slow = after(50, false);
    const CameraState fast = after(400, false);
    const CameraState split = after(400, true);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(slow.position[i], fast.position[i], 1e-6);
        EXPECT_NEAR(split.position[i], fast.position[i], 2.0); // It starts one report later.
    }
}

TEST(SpaceMouseTest, StopsWhenTheCapIsLetGoOrReportsEnd) {
    SpaceMouseController device;
    EXPECT_TRUE(device.Motion(5.0).IsNone());
    device.Feed(Packet(kFull, 0, 0), 5.0);
    EXPECT_FALSE(device.Motion(5.05).IsNone());
    EXPECT_TRUE(device.Motion(6.0).IsNone());
    device.Feed(Packet(kFull, 0, 0), 7.0);
    device.Feed(Packet(0, 0, 0), 7.01);
    EXPECT_TRUE(device.Motion(7.01).IsNone());
    device.Feed(Packet(5, 0, 0, 0, -4, 0), 8.0); // Too small to be meant
    EXPECT_TRUE(device.Motion(8.0).IsNone());
}

TEST(SpaceMouseTest, PaddedReportsOfMovementsDoNotStopTurns) {
    SpaceMouseController device;
    SpaceMousePacket turn = Packet(0, 0, 0, 0, 0, kFull);
    turn.hasTranslation = false;
    device.Feed(turn, 0.0);
    device.Feed(Packet(kFull, 0, 0), 0.01);
    EXPECT_NE(device.Motion(0.01).spin, 0.0);
    EXPECT_NE(device.Motion(0.01).right, 0.0);
}

TEST(SpaceMouseTest, FollowsTheSettings) {
    SpaceMouseController device;
    device.Feed(Packet(80, 0, 0, 0, 280, 120), 0.0);
    device.Config().dominantMode = true;
    EXPECT_EQ(device.Motion(0.0).right, 0.0);
    EXPECT_EQ(device.Motion(0.0).spin, 0.0);
    EXPECT_GT(device.Motion(0.0).roll, 0.0);
    device.Config().dominantMode = false;
    device.Config().lockHorizonRoll = true;
    EXPECT_EQ(device.Motion(0.0).roll, 0.0);
    EXPECT_NE(device.Motion(0.0).spin, 0.0);
    device.Config().enableRotation = false;
    EXPECT_EQ(device.Motion(0.0).spin, 0.0);

    device.Config() = SpaceMouseConfig::Default();
    device.Feed(Packet(kFull, -kFull, -kFull, kFull, kFull, kFull), 0.0);
    const auto usual = device.Motion(0.0);
    device.Config().reverseRight = device.Config().reverseForward = device.Config().reverseUp = true;
    device.Config().reverseTilt = device.Config().reverseRoll = device.Config().reverseSpin = true;
    const auto reversed = device.Motion(0.0);
    EXPECT_DOUBLE_EQ(reversed.right, -usual.right);
    EXPECT_DOUBLE_EQ(reversed.up, -usual.up);
    EXPECT_DOUBLE_EQ(reversed.towards, -usual.towards);
    EXPECT_DOUBLE_EQ(reversed.tilt, -usual.tilt);
    EXPECT_DOUBLE_EQ(reversed.roll, -usual.roll);
    EXPECT_DOUBLE_EQ(reversed.spin, -usual.spin);

    // Pulling up comes closer, and pushing away moves the model up.
    device.Config() = SpaceMouseConfig::Default();
    device.Config().zoomBy = SpaceMouseZoom::UpDown;
    device.Feed(Packet(0, 0, -kFull), 0.0);
    EXPECT_GT(device.Motion(0.0).towards, 0.0);
    EXPECT_EQ(device.Motion(0.0).up, 0.0);
    device.Feed(Packet(0, -kFull, 0), 0.0);
    EXPECT_GT(device.Motion(0.0).up, 0.0);
    EXPECT_EQ(device.Motion(0.0).towards, 0.0);
}

TEST(SpaceMouseTest, CameraModeMovesTheCamera) {
    SpaceMouseController device;
    device.Config().navigationMode = SpaceMouseNavigationMode::CameraMode;
    device.Feed(Packet(kFull, 0, 0), 0.0);
    EXPECT_LT(Moved(device, kMiddle).x, -50.0);
    device.Feed(Packet(0, -kFull, 0), 0.0); // Forward: closer
    EXPECT_GT(Moved(device, kRightSide).x, 1.0);
    EXPECT_GT(Moved(device, kRightSide, true).x, 1.0);
    device.Feed(Packet(0, 0, 0, 0, 0, kFull), 0.0); // Look to the right, from the same place
    const CameraState turned = desktop::MovedCamera(
        FrontCamera(), device.Motion(0.0), 0.1, {}, SpaceMouseNavigationMode::CameraMode);
    EXPECT_NEAR(turned.position[1], -200.0, 1e-9);
    EXPECT_LT(Moved(device, kMiddle).x, -50.0);
}

TEST(SpaceMouseTest, TurnsAroundTheModelOrWhatIsInTheMiddle) {
    const CameraState camera = FrontCamera();
    const BoundingBox small{{0, -10, -10}, {20, 10, 10}};
    const Vec3 middle = desktop::SpaceMousePivot(camera, 800, 800, small, Vec3{1, 2, 3});
    EXPECT_EQ(middle.x, 10.0);
    EXPECT_EQ(middle.y, 0.0);
    const BoundingBox large{{-500, 50, -500}, {500, 70, 500}};
    EXPECT_EQ(desktop::SpaceMousePivot(camera, 800, 800, large, Vec3{1, 2, 3}).y, 2.0);
    // Nothing in the middle: as far away as the model
    const Vec3 depth = desktop::SpaceMousePivot(camera, 800, 800, large, std::nullopt);
    EXPECT_NEAR(depth.y, 60.0, 1e-9);
    EXPECT_NEAR(depth.x, 0.0, 1e-9);
    EXPECT_NEAR(desktop::SpaceMousePivot(camera, 800, 800, std::nullopt, std::nullopt).y, 0.0, 1e-9);

    const CameraState focused = desktop::FocusedAt(camera, {5, 60, 5});
    EXPECT_NEAR(focused.focalPoint[1], 60.0, 1e-9);
    EXPECT_NEAR(focused.focalPoint[0], 0.0, 1e-9);
    EXPECT_EQ(focused.position, camera.position);
    EXPECT_EQ(desktop::FocusedAt(camera, {0, -300, 0}), camera); // Behind it
}

TEST(SpaceMouseTest, ButtonsReportOnce) {
    SpaceMouseController ctrl;
    const auto p1 = ctrl.UpdateButtons((1u << 0) | (1u << 1));
    ASSERT_EQ(p1.size(), 2u);
    EXPECT_EQ(ctrl.CommandForButton(p1[0]), "ui.marking_menu");
    EXPECT_EQ(ctrl.CommandForButton(p1[1]), "view.fit_all");
    // Held buttons do not re-fire
    EXPECT_TRUE(ctrl.UpdateButtons((1u << 0) | (1u << 1)).empty());
    // New press on bit 13 fires only bit 13
    const auto p2 = ctrl.UpdateButtons((1u << 1) | (1u << 13));
    ASSERT_EQ(p2.size(), 1u);
    EXPECT_EQ(p2[0], 13);
    EXPECT_EQ(ctrl.CommandForButton(13), "edit.undo");
}

TEST(SpaceMouseTest, EachMovementHasItsOwnSpeed) {
    SpaceMouseController device;
    SpaceMousePacket packet;
    packet.hasTranslation = packet.hasRotation = true;
    packet.tx = 300;
    packet.rz = 200;
    device.Feed(packet, 1.0);
    const auto normal = device.Motion(1.0);
    device.Config().speedSpin = 3.0;
    device.Config().overallSpeed = 2.0;
    EXPECT_NEAR(device.Motion(1.0).right, 2.0 * normal.right, 1.0e-9);
    EXPECT_NEAR(device.Motion(1.0).spin, 6.0 * normal.spin, 1.0e-9);
    device.Config().dominantMode = true; // By how the cap is held, not by the speeds
    EXPECT_NE(device.Motion(1.0).right, 0.0);
    EXPECT_EQ(device.Motion(1.0).spin, 0.0);
    device.Config().activeRight = false; // Leaves the twist as the strongest
    EXPECT_EQ(device.Motion(1.0).right, 0.0);
    EXPECT_NE(device.Motion(1.0).spin, 0.0);
}
