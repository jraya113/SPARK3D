#include "spark3d/ui/desktop/spacemouse_controller.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

using spark3d::ui::desktop::SpaceMouseConfig;
using spark3d::ui::desktop::SpaceMouseController;
using spark3d::ui::desktop::SpaceMouseModel;
using spark3d::ui::desktop::SpaceMouseNavigationMode;
using spark3d::ui::desktop::SpaceMousePacket;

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

TEST(SpaceMouseTest, FiltersDeadzoneDominantModeLocksAndRisingEdgeButtons) {
    SpaceMouseController ctrl;

    // Below deadzone -> zero motion
    SpaceMousePacket smallPkt;
    smallPkt.hasTranslation = true;
    smallPkt.hasRotation = true;
    smallPkt.tx = 5;
    smallPkt.ry = -4;
    EXPECT_FALSE(ctrl.ProcessMotion(smallPkt).hasMotion);

    // Dominant Mode isolates strongest axis
    ctrl.Config().dominantMode = true;
    SpaceMousePacket multi;
    multi.hasTranslation = true;
    multi.hasRotation = true;
    multi.tx = 80;
    multi.ry = 280;
    multi.rz = 120;
    const auto dom = ctrl.ProcessMotion(multi);
    EXPECT_TRUE(dom.hasMotion);
    EXPECT_DOUBLE_EQ(dom.panX, 0.0);
    EXPECT_DOUBLE_EQ(dom.rollDeg, 0.0);
    EXPECT_GT(dom.orbitAzimuthDeg, 0.0);

    // Horizon lock suppresses roll even without Dominant Mode
    ctrl.Config().dominantMode = false;
    ctrl.Config().lockHorizonRoll = true;
    const auto locked = ctrl.ProcessMotion(multi);
    EXPECT_DOUBLE_EQ(locked.rollDeg, 0.0);
    EXPECT_NE(locked.panX, 0.0);

    // Camera mode flips navigation sign relative to Object mode
    ctrl.Config().lockHorizonRoll = false;
    ctrl.Config().navigationMode = SpaceMouseNavigationMode::CameraMode;
    const auto cam = ctrl.ProcessMotion(multi);
    EXPECT_LT(cam.orbitAzimuthDeg, 0.0);

    // Rising-edge button events & default bindings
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
