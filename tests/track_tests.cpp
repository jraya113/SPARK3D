// Tracks of links with the wheels that they run on.
#include "spark3d/generators/tracks.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <tuple>

namespace {

using namespace spark3d::generators;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

double VolumeOf(const Shape& shape) { return KernelAdapter::ComputeVolume(shape).value; }
double Shared(const Shape& a, const Shape& b) {
    const auto common = KernelAdapter::Boolean(a, b, BooleanOp::Common);
    return common ? VolumeOf(common.value) : 0.0; // Fails when nothing is left
}
void ExpectGood(const spark3d::kernel::Result<Shape>& part, const std::string& what) {
    ASSERT_TRUE(part) << what << ": " << part.error;
    EXPECT_TRUE(KernelAdapter::Validate(part.value).isValid) << what;
    EXPECT_GT(VolumeOf(part.value), 0.0) << what;
}

/// The track of a small robot, with wheels about as large as toothed pulleys T10 with 12 teeth.
TrackSpec Small() { return {}; }

} // namespace

TEST(TrackTest, WholeLinksCloseTheTrack) {
    const auto facts = DescribeTrack(Small());
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_EQ(facts.value.links, 30) << "two times 120 mm and once around 10 teeth";
    EXPECT_NEAR(facts.value.centerDistance, 120.0, 0.5);
    EXPECT_NEAR(facts.value.diameter, 12.0 / std::sin(std::numbers::pi / 10.0), 1e-9);
    EXPECT_NEAR(facts.value.driveDiameter * std::numbers::pi, 120.0, 1e-9) << "ten links in each turn";
    EXPECT_NEAR(facts.value.length, 360.0, 1e-9);

    // The distance gives way by at most the half of a link, and never makes the wheels touch.
    for (const double wanted : {60.0, 97.3, 101.0, 333.3}) {
        auto s = Small();
        s.matingTeeth = 7;
        s.centerDistance = wanted;
        const auto other = DescribeTrack(s);
        ASSERT_TRUE(other) << other.error;
        EXPECT_NEAR(other.value.centerDistance, wanted, 0.3 * s.pitch) << wanted;
        EXPECT_LT(other.value.groundLength, other.value.centerDistance);
    }
}

TEST(TrackTest, WheelsLinksAndPinsDoNotRunIntoEachOther) {
    for (const auto& [teeth, other, pad] : {std::tuple{10, 10, TrackPad::Bar}, std::tuple{14, 8, TrackPad::Flat}, std::tuple{6, 9, TrackPad::Chevron},
                                            std::tuple{24, 12, TrackPad::None}}) {
        auto s = Small();
        s.teeth = teeth;
        s.matingTeeth = other;
        s.pad = pad;
        const std::string name = std::to_string(teeth) + " and " + std::to_string(other) + " teeth";
        const auto facts = DescribeTrack(s);
        ASSERT_TRUE(facts) << name << facts.error;
        const auto first = MakeTrackWheel(s, false, {5.0, 12.0, 4.0, false});
        const auto second = MakeTrackWheel(s, true);
        const auto track = MakeTrack(s);
        ExpectGood(first, name);
        ExpectGood(second, name);
        ExpectGood(track, name);
        EXPECT_LT(Shared(first.value, track.value), 1e-3 * VolumeOf(track.value) / facts.value.links) << name;
        EXPECT_LT(Shared(second.value, track.value), 1e-3 * VolumeOf(track.value) / facts.value.links) << name;

        const auto parts = spark3d::kernel::SolidsIn(track.value);
        ASSERT_EQ(parts.size(), 2U * static_cast<std::size_t>(facts.value.links)) << "a link and a pin each: " << name;
        for (std::size_t i = 0; i < 2 * static_cast<std::size_t>(facts.value.links); i += 2) {
            const auto next = (i + 2) % parts.size();
            EXPECT_LT(Shared(parts[i], parts[next]), 1e-6) << name << ", links " << i / 2;
            EXPECT_LT(Shared(parts[i], parts[i + 1]), 1e-6) << name << ", pin " << i / 2;
            EXPECT_LT(Shared(parts[next], parts[i + 1]), 1e-6) << name << ", pin " << i / 2;
        }
    }
}

TEST(TrackTest, PadsPointOutwards) {
    auto s = Small();
    s.pad = TrackPad::None;
    const auto plain = KernelAdapter::ComputeBoundingBox(MakeTrack(s).value);
    s.pad = TrackPad::Flat;
    s.padHeight = 3.0;
    const auto padded = KernelAdapter::ComputeBoundingBox(MakeTrack(s).value);
    ASSERT_TRUE(plain && padded);
    EXPECT_NEAR(padded.value.max.y - plain.value.max.y, 3.0, 0.05);
    EXPECT_NEAR(plain.value.min.y - padded.value.min.y, 3.0, 0.05);
    EXPECT_NEAR(padded.value.max.y - padded.value.min.y, DescribeTrack(s).value.height, 0.1);
}

TEST(TrackTest, OneLinkLiesFlatForPrinting) {
    double flat = 0.0;
    for (const auto pad : {TrackPad::Flat, TrackPad::Bar, TrackPad::Chevron, TrackPad::None}) {
        auto s = Small();
        s.pad = pad;
        const auto link = MakeTrackLink(s);
        ExpectGood(link, "link");
        const auto box = KernelAdapter::ComputeBoundingBox(link.value).value;
        EXPECT_NEAR(box.min.z, 0.0, 0.01);
        EXPECT_NEAR(box.max.z, s.thickness + (pad == TrackPad::None ? 0.0 : s.padHeight), 0.01);
        EXPECT_NEAR(box.max.y - box.min.y, s.width, 0.01);
        EXPECT_NEAR(box.max.x - box.min.x, s.pitch + s.thickness, 0.01);
        flat = pad == TrackPad::Flat ? VolumeOf(link.value) : flat;
        EXPECT_LE(VolumeOf(link.value), flat);
        const auto pin = MakeTrackPin(s);
        ExpectGood(pin, "pin");
        EXPECT_LT(Shared(link.value, pin.value), 1e-6);
    }
}

TEST(TrackTest, SaysWhatDoesNotFit) {
    const auto error = [](auto change) {
        auto s = Small();
        change(s);
        return DescribeTrack(s).error;
    };
    EXPECT_NE(error([](auto& s) { s.centerDistance = 30; }).find("too close"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.thickness = 2; }).find("too thin"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.thickness = 10; }).find("too thick"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.width = 9; }).find("too narrow"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.teeth = 4; }).find("6 to 120"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.centerDistance = 9000; }).find("more than 400"), std::string::npos);
    EXPECT_NE(error([](auto& s) { s.padHeight = 0; }).find("height"), std::string::npos);
    EXPECT_FALSE(MakeTrackWheel(Small(), false, {36.0, 0, 0, false}));
}

TEST(TrackTest, TheSamePartsAreMadeOnlyOnce) {
    auto s = Small();
    s.width = 26.0;
    const auto track = MakeTrack(s);
    const auto wheel = MakeTrackWheel(s, true);
    ASSERT_TRUE(track && wheel);
    EXPECT_EQ(MakeTrack(s).value.Impl(), track.value.Impl());
    EXPECT_EQ(MakeTrackWheel(s, true).value.Impl(), wheel.value.Impl());
    EXPECT_NE(MakeTrackWheel(s, false).value.Impl(), wheel.value.Impl());
    EXPECT_NE(MakeTrackWheel(s, true, {.bore = 4.0}).value.Impl(), wheel.value.Impl());
    s.pin = 2.0;
    EXPECT_NE(MakeTrack(s).value.Impl(), track.value.Impl());
}
