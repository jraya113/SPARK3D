#include "spark3d/electronics/device.hpp"
#include "spark3d/electronics/kicad.hpp"

#include "kicad_test_board.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#ifdef SPARK3D_HAS_KICAD_DEVICE
#include "spark3d/electronics/kicad_device.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#endif

namespace {

namespace fs = std::filesystem;
using spark3d::electronics::Component;
using spark3d::electronics::Device;
using spark3d::electronics::ParseDevice;
using spark3d::electronics::ParseKicadBoard;

std::string Replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

Component Find(const Device& device, const std::string& reference) {
    const auto it = std::find_if(device.components.begin(), device.components.end(),
                                 [&](const Component& c) { return c.reference == reference; });
    EXPECT_NE(it, device.components.end()) << reference;
    return *it;
}

class ElectronicsTest : public ::testing::Test {
protected:
    ElectronicsTest() {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = fs::temp_directory_path() / (std::string("spark3d_electronics_") + test->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        std::ofstream(folder / "my board.kicad_pcb", std::ios::binary) << TestBoard();
        board = folder / "my board.kicad_pcb";
    }
    ~ElectronicsTest() override {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    fs::path folder;
    fs::path board;
};

TEST(KicadBoardTest, OutlineIsMeasuredAndCentered) {
    const auto read = ParseKicadBoard(TestBoard());
    ASSERT_TRUE(read) << read.error;
    const auto& device = read.value.device;
    // The round end reaches 10 mm past the straight sides.
    EXPECT_NEAR(device.size.u, 40.0, 1e-9);
    EXPECT_NEAR(device.size.v, 20.0, 1e-9);
    EXPECT_NEAR(device.thickness, 1.2, 1e-9);
    EXPECT_NEAR(read.value.origin.u, 120.0, 1e-9);
    EXPECT_NEAR(read.value.origin.v, 60.0, 1e-9);
}

TEST(KicadBoardTest, ConnectorPinsHavePlacesAndConnections) {
    const auto read = ParseKicadBoard(TestBoard());
    ASSERT_TRUE(read) << read.error;
    const auto connectors = read.value.device.Connectors();
    ASSERT_EQ(connectors.size(), 1u);
    const auto& j1 = *connectors.front();
    EXPECT_EQ(j1.reference, "J1");
    EXPECT_EQ(j1.value, "Power \"in\"");
    ASSERT_EQ(j1.pins.size(), 2u);
    EXPECT_EQ(j1.pins[0].name, "Pin_1");
    EXPECT_EQ(j1.pins[0].net, "GND");
    EXPECT_NEAR(j1.pins[0].position.x, -10.0, 1e-9);
    EXPECT_NEAR(j1.pins[0].position.y, 0.0, 1e-9);
    EXPECT_NEAR(j1.pins[0].position.z, 1.2, 1e-9);
    // KiCad turns counterclockwise, which takes a pin below the first one to its right.
    EXPECT_EQ(j1.pins[1].net, "OUT");
    EXPECT_NEAR(j1.pins[1].position.x, -10.0 + 2.54, 1e-9);
    EXPECT_NEAR(j1.pins[1].position.y, 0.0, 1e-9);
}

TEST(KicadBoardTest, PartsOnTheBottomAreRead) {
    const auto read = ParseKicadBoard(TestBoard());
    ASSERT_TRUE(read) << read.error;
    const auto r1 = Find(read.value.device, "R1");
    EXPECT_EQ(r1.value, "10k");
    EXPECT_TRUE(r1.onBottom);
    EXPECT_FALSE(r1.isConnector);
    ASSERT_EQ(r1.pins.size(), 2u);
    EXPECT_EQ(r1.pins[0].net, "OUT");
    EXPECT_NEAR(r1.pins[0].position.x, 4.2, 1e-9);
    EXPECT_NEAR(r1.pins[0].position.y, -5.0, 1e-9);
    EXPECT_NEAR(r1.pins[0].position.z, 0.0, 1e-9);
    EXPECT_TRUE(Find(read.value.device, "H1").pins.empty());
    EXPECT_EQ(read.value.device.Nets(), (std::vector<std::string>{"GND", "OUT"}));
}

// KiCad 8 writes the texts as properties, and KiCad 10 leaves out the numbers of connections.
TEST(KicadBoardTest, NewerFilesGiveTheSame) {
    const auto old = ParseKicadBoard(TestBoard());
    ASSERT_TRUE(old) << old.error;
    auto text = Replaced(TestBoard(), "(fp_text reference \"R1\"", "(property \"Reference\" \"R1\"");
    text = Replaced(text, "(fp_text value \"10k\"", "(property \"Value\" \"10k\"");
    text = Replaced(text, "(layers \"B.Cu\") (net 2 \"OUT\")", "(layers \"B.Cu\") (net \"OUT\")");
    const auto read = ParseKicadBoard(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(Serialize(read.value.device), Serialize(old.value.device));
}

TEST(KicadBoardTest, SlashInANameIsReadable) {
    std::string text = TestBoard();
    while (text.find("\"OUT\"") != std::string::npos) {
        text = Replaced(text, "\"OUT\"", "\"/VPP{slash}MCLR\"");
    }
    const auto read = ParseKicadBoard(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.device.Nets(), (std::vector<std::string>{"/VPP/MCLR", "GND"}));
}

TEST(KicadBoardTest, DamagedFilesAreRefused) {
    const std::string whole = TestBoard();
    EXPECT_FALSE(ParseKicadBoard(""));
    EXPECT_FALSE(ParseKicadBoard("(kicad_sch (version 1))"));
    EXPECT_FALSE(ParseKicadBoard(whole.substr(0, whole.size() / 2)));
    EXPECT_FALSE(ParseKicadBoard(whole + ")"));
    EXPECT_FALSE(ParseKicadBoard("(kicad_pcb \"open"));
    EXPECT_FALSE(ParseKicadBoard("(kicad_pcb \"open\\"));
    EXPECT_FALSE(ParseKicadBoard(std::string(1000000, '(')));
    const auto noOutline = ParseKicadBoard("(kicad_pcb (general (thickness 1.6)))");
    EXPECT_NE(noOutline.error.find("outline"), std::string::npos) << noOutline.error;
}

TEST(KicadBoardTest, JumpersAreNotConnectors) {
    auto text = Replaced(TestBoard(), "\"J1\"", "\"JP1\"");
    text = Replaced(text, "Connector_PinHeader_2.54mm:", "Jumper:");
    const auto read = ParseKicadBoard(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_TRUE(read.value.device.Connectors().empty());
}

TEST(DeviceTest, IsTheSameAfterSaving) {
    auto read = ParseKicadBoard(TestBoard());
    ASSERT_TRUE(read) << read.error;
    read.value.device.name = "Tester";
    const auto text = Serialize(read.value.device);
    const auto again = ParseDevice(text);
    ASSERT_TRUE(again) << again.error;
    EXPECT_EQ(Serialize(again.value), text);
    EXPECT_EQ(again.value.name, "Tester");
    EXPECT_EQ(again.value.Connectors().size(), 1u);
    EXPECT_NEAR(Find(again.value, "R1").pins[0].position.x, 4.2, 1e-9);
}

TEST(DeviceTest, DamagedOrNewerTextIsRefused) {
    EXPECT_FALSE(ParseDevice(""));
    EXPECT_FALSE(ParseDevice("{}"));
    EXPECT_FALSE(ParseDevice("[1, 2]"));
    const auto newer = ParseDevice(R"({"version": 999})");
    EXPECT_NE(newer.error.find("newer"), std::string::npos) << newer.error;
}

TEST(DeviceTest, TextOutsideUtf8CanBeSaved) {
    Device device;
    device.name = "10 \xb5" "F";
    EXPECT_TRUE(ParseDevice(Serialize(device)));
}

#ifndef _WIN32
/// A stand-in for KiCad that writes its arguments to the output file.
fs::path FakeKicad(const fs::path& folder, const std::string& commands) {
    const auto program = folder / "kicad-cli";
    std::ofstream(program) << "#!/bin/sh\n" << commands << "\n";
    fs::permissions(program, fs::perms::owner_all);
    return program;
}

TEST_F(ElectronicsTest, KicadIsAskedForTheStepFile) {
    const auto program = FakeKicad(folder, R"(for a in "$@"; do case "$a" in --output=*) out="${a#--output=}";; esac; done
printf '%s\n' "$@" > "$out")");
    const auto step = folder / "out.step";
    const auto made = spark3d::electronics::ExportKicadBoardToStep(program, board, {120.5, -60.0}, step);
    ASSERT_TRUE(made) << made.error;
    std::ifstream in(step);
    const std::string arguments{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    EXPECT_NE(arguments.find("--user-origin=120.500000x-60.000000mm\n"), std::string::npos) << arguments;
    EXPECT_NE(arguments.find(board.string() + "\n"), std::string::npos) << arguments;
}

TEST_F(ElectronicsTest, FailureOfKicadIsReported) {
    const auto step = folder / "out.step";
    std::ofstream(step) << "left from before";
    const auto failed = spark3d::electronics::ExportKicadBoardToStep(FakeKicad(folder, "exit 3"), board, {}, step);
    EXPECT_FALSE(failed);
    EXPECT_NE(failed.error.find("exit code 3"), std::string::npos) << failed.error;

    const auto slow = spark3d::electronics::ExportKicadBoardToStep(
        FakeKicad(folder, "exec sleep 20"), board, {}, step, std::chrono::milliseconds(200));
    EXPECT_NE(slow.error.find("in time"), std::string::npos) << slow.error;
}
#endif

#ifdef SPARK3D_HAS_KICAD_DEVICE
TEST_F(ElectronicsTest, InstalledKicadMakesTheBoardWhereItsPinsAre) {
    if (spark3d::electronics::FindKicadCli().empty()) {
        GTEST_SKIP() << "KiCad is not installed";
    }
    const auto made = spark3d::electronics::ImportKicadDevice(board);
    ASSERT_TRUE(made) << made.error;
    ASSERT_FALSE(made.value.parts.empty());
    EXPECT_EQ(made.value.parts.front().name, "Board");
    const auto box = spark3d::kernel::KernelAdapter::ComputeBoundingBox(made.value.parts.front().shape);
    ASSERT_TRUE(box) << box.error;
    EXPECT_NEAR(box.value.SizeX(), 40.0, 0.2);
    EXPECT_NEAR(box.value.SizeY(), 20.0, 0.2);
    EXPECT_NEAR(box.value.min.x, -20.0, 0.1);
    EXPECT_NEAR(box.value.min.y, -10.0, 0.1);
    EXPECT_NEAR(box.value.min.z, 0.0, 0.1);
    // KiCad can make another thickness than the 1.2 mm in the file. The pins must lie on the shape.
    const auto& device = made.value.device;
    EXPECT_NEAR(device.thickness, box.value.max.z, 1e-6);
    for (const auto& component : device.components) {
        EXPECT_NEAR(component.position.z, component.onBottom ? 0.0 : box.value.max.z, 1e-6) << component.reference;
    }
    EXPECT_EQ(made.value.withoutShape, (std::vector<std::string>{"J1", "R1"}));
}
#endif

} // namespace
