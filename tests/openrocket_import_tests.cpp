#include "openrocket_test_design.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/openrocket_import.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/openrocket_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
using document::ImportedRocket;
namespace param = document::param;

// Packed by zlib, one block with the fixed code and one with a code of its own.
constexpr unsigned char kFixed[] = {
    0xB3, 0xC9, 0x2F, 0x48, 0xCD, 0x2B, 0xCA, 0x4F, 0xCE, 0x4E, 0x2D, 0xB1, 0xB3, 0x81, 0xD0, 0xFA, 0x76,
    0x36, 0xFA, 0x48, 0xA2, 0x00};
constexpr unsigned char kDynamic[] = {
    0x6D, 0x96, 0x6B, 0x4E, 0x02, 0x31, 0x00, 0x84, 0xAF, 0x62, 0x7A, 0x01, 0x3A, 0x2B, 0xD0, 0x36, 0x59,
    0x7B, 0x06, 0xAF, 0x00, 0xCB, 0xAA, 0x60, 0x04, 0x62, 0xBC, 0x7F, 0xDC, 0xBE, 0xA7, 0x8F, 0xFE, 0x21,
    0x33, 0xFC, 0xF9, 0x32, 0xB4, 0x5F, 0x98, 0x1F, 0xCF, 0xF5, 0xFE, 0xFB, 0x58, 0xBE, 0xD7, 0x3F, 0x3B,
    0xA7, 0xCF, 0xFB, 0xE9, 0x67, 0xB5, 0xEF, 0xA7, 0x2D, 0x5C, 0xE6, 0x9D, 0x0F, 0xF3, 0x2E, 0x7D, 0xF7,
    0x7C, 0xB9, 0xBF, 0x09, 0x29, 0xEC, 0x69, 0xDE, 0x3D, 0x63, 0x82, 0xB0, 0xE7, 0x73, 0x89, 0x93, 0xB0,
    0xCB, 0xB2, 0x94, 0xFC, 0x2A, 0xEC, 0x65, 0x3B, 0xA5, 0xD8, 0x0B, 0xBB, 0xBA, 0x53, 0x9A, 0x83, 0xB0,
    0x1F, 0xFE, 0x94, 0xEA, 0x28, 0xEC, 0x67, 0x38, 0xA5, 0x53, 0xC2, 0x7E, 0x95, 0xA4, 0x85, 0xBD, 0x5E,
    0x4B, 0x34, 0xC2, 0xDE, 0x6E, 0x37, 0xA2, 0x72, 0x90, 0xDB, 0xA1, 0xC6, 0x83, 0x9E, 0x99, 0x15, 0x01,
    0xB6, 0xE2, 0x45, 0x04, 0xAE, 0x98, 0xE1, 0xA0, 0x29, 0x7A, 0x62, 0xCA, 0x01, 0x97, 0x0A, 0xC7, 0xBA,
    0x1D, 0x6A, 0x3C, 0xEF, 0x95, 0x91, 0x11, 0x98, 0x2B, 0xEC, 0x29, 0x62, 0x57, 0xE4, 0x93, 0x23, 0xA7,
    0xE8, 0xA9, 0x29, 0x07, 0x62, 0x2A, 0xE2, 0xC4, 0xD4, 0xA4, 0x89, 0xA9, 0xCA, 0x13, 0x53, 0x17, 0xB1,
    0x2B, 0xF2, 0xC9, 0x91, 0x53, 0xF4, 0xD4, 0xF4, 0xFB, 0x06, 0x62, 0x2A, 0xE2, 0xCE, 0xD4, 0xA4, 0x99,
    0xA9, 0xCA, 0x2B, 0x53, 0x97, 0x6E, 0x06, 0x93, 0xBF, 0x3A, 0x72, 0x8A, 0x9E, 0x9A, 0x72, 0x20, 0xA6,
    0x22, 0xEE, 0x4C, 0x4D, 0x9A, 0x99, 0xAE, 0x60, 0x5E, 0x99, 0xBA, 0x74, 0x3D, 0x98, 0x7C, 0xEF, 0xC8,
    0x29, 0x7A, 0x6A, 0xCA, 0x81, 0x98, 0x8A, 0xB8, 0x33, 0x35, 0x69, 0x66, 0xAA, 0xF2, 0xCA, 0xD4, 0xA5,
    0xEB, 0xC1, 0xE4, 0x7B, 0x47, 0x4E, 0xCF, 0xC4, 0x53, 0x53, 0x0E, 0xC4, 0x54, 0xC4, 0x9D, 0xA9, 0x49,
    0x33, 0x53, 0x95, 0x57, 0xA6, 0x2E, 0xBF, 0x40, 0x22, 0x3F, 0x38, 0x72, 0x8A, 0x9E, 0x9A, 0x72, 0x20,
    0xA6, 0x22, 0xEE, 0x4C, 0x8F, 0x38, 0xCD, 0x4C, 0x55, 0x5E, 0x99, 0xBA, 0xFC, 0x0A, 0x89, 0xFC, 0xE8,
    0xC8, 0x29, 0x7A, 0x6A, 0xCA, 0x81, 0x98, 0x8A, 0xB8, 0x33, 0x35, 0x69, 0x66, 0xAA, 0xF2, 0xCA, 0xD4,
    0xE5, 0x57, 0x48, 0xE4, 0xAA, 0x56, 0x9C, 0x6A, 0x1C, 0xA7, 0x5A, 0xC9, 0xA9, 0xCE, 0x72, 0xAA, 0xD7,
    0x9C, 0x1A, 0x78, 0x4E, 0x0D, 0x45, 0x57, 0x9B, 0x4E, 0x35, 0xAA, 0x53, 0xAD, 0xEB, 0x74, 0xE7, 0x3A,
    0xDD, 0xBB, 0x4E, 0x0F, 0x5C, 0xA7, 0x47, 0xAE, 0xD3, 0xB5, 0xEB, 0x74, 0xE3, 0x3A, 0xDD, 0xBA, 0x4E,
    0x77, 0xAE, 0xD3, 0xBD, 0xEB, 0xF4, 0xC0, 0x75, 0x66, 0xE4, 0x3A, 0x53, 0xBB, 0xCE, 0x34, 0xAE, 0x33,
    0xAD, 0xEB, 0x4C, 0xE7, 0x3A, 0xD3, 0xBB, 0xCE, 0x0C, 0x5C, 0x67, 0x46, 0xAE, 0x33, 0xB5, 0xEB, 0x4C,
    0xE3, 0x3A, 0xC8, 0x56, 0x76, 0x90, 0x9D, 0xED, 0x20, 0x7B, 0xDD, 0x41, 0x0E, 0x7C, 0x07, 0x39, 0x12,
    0x1E, 0x64, 0x6D, 0x3C, 0xC8, 0x46, 0x79, 0x90, 0xAD, 0xF3, 0x20, 0x3B, 0xE9, 0x41, 0xF6, 0xD6, 0x03,
    0x06, 0xDA, 0x03, 0x46, 0xDE, 0x03, 0x6A, 0xF1, 0x01, 0x8D, 0xF9, 0x80, 0x56, 0x7D, 0x40, 0xE7, 0x3E,
    0xA0, 0x97, 0x1F, 0x30, 0xB0, 0x1F, 0x30, 0xD2, 0x1F, 0x90, 0xFD, 0xB7, 0xA3, 0xFF, 0x29, 0xFF};

template <std::size_t N>
std::string_view Bytes(const unsigned char (&bytes)[N]) {
    return {reinterpret_cast<const char*>(bytes), N};
}

std::string Design() { return std::string(test::kOpenRocketDesign); }

ImportedRocket Import(const std::string& bytes) {
    auto rocket = document::ImportOpenRocket(bytes, rocketry::ReadRaspMotors(test::kOpenRocketTestMotor).motors);
    EXPECT_TRUE(rocket) << rocket.error;
    return rocket ? std::move(rocket.value) : ImportedRocket{};
}

const FeatureNode& Named(const ImportedRocket& rocket, const std::string& name) {
    static const FeatureNode kNone;
    const auto& all = rocket.state.features;
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& f) { return f.name == name; });
    EXPECT_NE(it, all.end()) << name;
    return it == all.end() ? kNone : *it;
}

rocketry::RocketDesign Built(const ImportedRocket& rocket) {
    const auto rockets = document::RocketsOf(rocket.state.features);
    EXPECT_EQ(rockets.size(), 1U);
    return rockets.empty() ? rocketry::RocketDesign{} : rockets.front().design;
}

bool Notes(const ImportedRocket& rocket, std::string_view words) {
    return std::any_of(rocket.notes.begin(), rocket.notes.end(),
                       [&](const auto& n) { return n.find(words) != std::string::npos; });
}

TEST(OpenRocketFile, UnpacksBothKindsOfCodes) {
    const auto fixed = rocketry::ReadOpenRocketFile(test::ZipOf("rocket.ork", Bytes(kFixed), 8, 34));
    EXPECT_EQ(fixed.error, "");
    const auto dynamic = rocketry::ReadOpenRocketFile(test::ZipOf("rocket.ork", Bytes(kDynamic), 8, 2228));
    ASSERT_EQ(dynamic.error, "");
    EXPECT_EQ(dynamic.root.Child("rocket")->Text("name"), "Packed");
    ASSERT_EQ(dynamic.root.children.size(), 121U);
    EXPECT_EQ(dynamic.root.children.back().text, "j");
    EXPECT_EQ(dynamic.root.children.back().Attribute("n"), "119");
}

TEST(OpenRocketFile, ReadsPlainAndGzipFiles) {
    EXPECT_EQ(rocketry::ReadOpenRocketFile(Design()).error, "");
    std::string gzip("\x1F\x8B\x08\x08\0\0\0\0\0\0a.ork\0", 16);
    gzip += Bytes(kFixed);
    EXPECT_EQ(rocketry::ReadOpenRocketFile(gzip).error, "");
}

TEST(OpenRocketFile, DamagedFilesGiveAnErrorAndNoCrash) {
    const auto zip = test::ZipOf("rocket.ork", Bytes(kDynamic), 8, 2228);
    for (std::size_t length = 0; length < zip.size(); length += 7) {
        EXPECT_NE(rocketry::ReadOpenRocketFile(zip.substr(0, length)).error, "") << length;
    }
    for (std::size_t at = 0; at < zip.size(); ++at) {
        auto broken = zip;
        broken[at] = static_cast<char>(broken[at] ^ 0x55);
        (void)rocketry::ReadOpenRocketFile(broken);
    }
    const auto text = Design();
    for (std::size_t length = 0; length < text.rfind("</openrocket>"); length += 97) {
        EXPECT_NE(rocketry::ReadOpenRocketFile(text.substr(0, length)).error, "") << length;
    }
    EXPECT_NE(rocketry::ReadOpenRocketFile("<html></html>").error.find("not an OpenRocket"), std::string::npos);
}

TEST(OpenRocketImport, MakesEveryPartWithItsSizes) {
    const auto rocket = Import(Design());
    EXPECT_EQ(rocket.name, "Tester & Co \xC2\xB0" "1");
    EXPECT_TRUE(rocket.notes.empty()) << rocket.notes.front();

    const auto& nose = Named(rocket, "Tip").parameters;
    EXPECT_NEAR(nose.at(param::kDiameter), 25.0, 1e-9); // From the tube, not the old number beside "auto"
    EXPECT_NEAR(nose.at(param::kShoulderLength), 20.0, 1e-9);
    EXPECT_NEAR(nose.at(param::kDensity), 1000.0, 1e-9);
    const auto& fins = Named(rocket, "Fins").parameters;
    EXPECT_EQ(fins.at(param::kCount), 4.0);
    EXPECT_NEAR(fins.at(param::kOffset), 10.0, 1e-9);
    EXPECT_NEAR(fins.at(param::kTurnDeg), 45.0, 1e-9);
    EXPECT_NEAR(fins.at(param::kDensity), 170.0, 1e-9);
    const auto& mount = Named(rocket, "Motor tube").parameters;
    EXPECT_NEAR(mount.at(param::kInnerDiameter), 18.2, 1e-9);
    EXPECT_NEAR(mount.at(param::kOffset), -5.0, 1e-9);
    EXPECT_NEAR(mount.at(param::kOverhang), 3.0, 1e-9);
    EXPECT_EQ(mount.at(param::kCount), 2.0);
    const auto& chute = Named(rocket, "Chute").parameters;
    EXPECT_NEAR(chute.at(param::kMass), 6.0, 1e-9);
    EXPECT_NEAR(chute.at(param::kCanopy), 300.0, 1e-9);
    EXPECT_NEAR(chute.at(param::kDragCoefficient), 0.8, 1e-9);
    EXPECT_NEAR(Named(rocket, "Altimeter").parameters.at(param::kOffset), 135.0, 1e-9);

    const auto design = Built(rocket);
    EXPECT_TRUE(design.Problems().empty());
    ASSERT_EQ(design.lugs.size(), 2U);
    EXPECT_NEAR(design.lugs[0].position, 0.13, 1e-9);
    EXPECT_NEAR(design.lugs[1].position, 0.23, 1e-9);
    EXPECT_NEAR(design.MountOf(0).aftPosition, 0.388, 1e-9);
}

TEST(OpenRocketImport, SolidsCanBeBuiltFromIt) {
    document::DocumentSession session;
    const auto loaded = session.LoadState(Import(Design()).state);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    EXPECT_TRUE(session.ValidateAll());
    for (const auto& f : session.ListFeatures()) {
        EXPECT_EQ(f.error, "") << f.name;
    }
}

TEST(OpenRocketImport, TakesTheMotorAndTheLaunchSiteOfTheUsualConfiguration) {
    const auto rocket = Import(Design());
    ASSERT_TRUE(rocket.flight.motor);
    EXPECT_EQ(rocket.flight.motor->name, "T10");
    EXPECT_EQ(rocket.flight.ejectionDelay, 5.0);
    EXPECT_NEAR(rocket.flight.railLength, 1.2, 1e-9);
    EXPECT_NEAR(rocket.flight.railTilt, 5.0, 1e-9);
    EXPECT_NEAR(rocket.flight.railDirection, 90.0, 1e-9);
    EXPECT_NEAR(rocket.flight.windSpeed, 3.0, 1e-9);
    EXPECT_NEAR(rocket.flight.windFrom, 180.0, 1e-9);
    EXPECT_NEAR(rocket.flight.siteHeight, 250.0, 1e-9);
    const auto saved = rocketry::ReadFlightSetup(rocket.state.properties.at("rocketFlight"));
    ASSERT_TRUE(saved.motor);
    EXPECT_EQ(saved.motor->name, "T10");

    const auto other = Import(test::With(Design(), "<designation>T10", "<designation>T99"));
    EXPECT_FALSE(other.flight.motor);
    EXPECT_TRUE(Notes(other, "Test Works T99"));
}

TEST(OpenRocketImport, AWeightMeasuredForAPartWithItsContentsIsShared) {
    const auto whole = Import(test::With(Design(), "<name>Sustainer</name>",
                                         "<name>Sustainer</name><overridemass>0.2</overridemass>"
                                         "<overridesubcomponentsmass>true</overridesubcomponentsmass>"));
    EXPECT_NEAR(rocketry::EmptyMass(Built(whole)).mass, 0.2, 2.0e-4);
    const auto alone = Import(test::With(Design(), "<name>Main tube</name>",
                                         "<name>Main tube</name><overridemass>0.05</overridemass>"));
    const double tube = 700.0 * 3.14159265358979 * 0.3 * (0.0125 * 0.0125 - 0.012 * 0.012);
    EXPECT_NEAR(rocketry::EmptyMass(Built(alone)).mass - rocketry::EmptyMass(Built(Import(Design()))).mass, 0.05 - tube, 1.0e-4);
}

std::string WithFreeFins(const std::string& points) {
    const auto text = test::With(Design(), "<trapezoidfinset>", "<freeformfinset>");
    return test::With(text, "</trapezoidfinset>", "<finpoints>" + points + "</finpoints></freeformfinset>");
}

TEST(OpenRocketImport, AFreeOutlineKeepsItsCorners) {
    const auto rocket = Import(WithFreeFins("<point x=\"0.0\" y=\"0.0\"/><point x=\"0.02\" y=\"0.03\"/><point x=\"0.04\" y=\"0.04\"/>"
                                            "<point x=\"0.06\" y=\"0.02\"/><point x=\"0.05\" y=\"0.0\"/>"));
    EXPECT_FALSE(Notes(rocket, "outline"));
    const auto& corners = Named(rocket, "Fins").polygon;
    ASSERT_EQ(corners.size(), 5U);
    EXPECT_NEAR(corners[2].u, 40.0, 1e-9);
    EXPECT_NEAR(corners[2].v, 40.0, 1e-9);
    const auto design = Built(rocket);
    ASSERT_EQ(design.fins.size(), 1U);
    EXPECT_NEAR(design.fins.front().Span(), 0.04, 1e-12);
    EXPECT_NEAR(design.fins.front().RootChord(), 0.05, 1e-12);
}

TEST(OpenRocketImport, AnOutlineThatCrossesItselfBecomesATrapezoidOfTheSameArea) {
    // The edge from the second to the third corner cuts the last one.
    const auto rocket = Import(WithFreeFins("<point x=\"0.0\" y=\"0.0\"/><point x=\"0.02\" y=\"0.04\"/><point x=\"0.06\" y=\"0.02\"/>"
                                            "<point x=\"0.03\" y=\"0.02\"/><point x=\"0.06\" y=\"0.03\"/><point x=\"0.05\" y=\"0.0\"/>"));
    EXPECT_TRUE(Notes(rocket, "outline"));
    const auto& fins = Named(rocket, "Fins").parameters;
    EXPECT_NEAR(fins.at(param::kRootChord), 50.0, 1e-9);
    EXPECT_NEAR(fins.at(param::kSpan), 40.0, 1e-9);
}

TEST(OpenRocketImport, SingleFinsAroundATubeBecomeOneSet) {
    const auto text = Design();
    const auto from = text.find("<trapezoidfinset>");
    const auto to = text.find("</trapezoidfinset>") + std::string_view("</trapezoidfinset>").size();
    const auto fin = test::With(text.substr(from, to - from), "<fincount>4", "<fincount>1");
    auto three = text;
    three.replace(from, to - from, fin + test::With(fin, ">45.0<", ">165.0<") + test::With(fin, ">45.0<", ">-75.0<"));
    const auto design = Built(Import(three));
    ASSERT_EQ(design.fins.size(), 1U);
    EXPECT_EQ(design.fins[0].count, 3);

    auto uneven = text;
    uneven.replace(from, to - from, fin + test::With(fin, ">45.0<", ">90.0<"));
    EXPECT_EQ(Built(Import(uneven)).fins.size(), 2U);
}

TEST(OpenRocketImport, SaysWhatItCannotTakeOver) {
    auto text = test::With(Design(), "<masscomponent>",
                           "<podset><name>Side pod</name></podset><tubefinset><name>Rings</name><fincount>6</fincount>"
                           "<length>0.05</length><radius>auto</radius><thickness>0.0005</thickness>"
                           "<material density=\"700.0\">Cardboard</material></tubefinset><masscomponent>");
    text = test::With(text, "<clusterconfiguration>single", "<clusterconfiguration>9-grid");
    text = test::With(text, "<cant>0.0", "<cant>2.0");
    const auto rocket = Import(text);
    EXPECT_TRUE(Notes(rocket, "Side pod"));
    EXPECT_TRUE(Notes(rocket, "Rings counts with its weight only"));
    EXPECT_TRUE(Notes(rocket, "group of motor tubes"));
    EXPECT_FALSE(rocket.flight.ejectionDelay);
    EXPECT_TRUE(Notes(rocket, "does not spin"));
    // Six tubes that touch each other are as thick as the body.
    EXPECT_NEAR(Named(rocket, "Rings").parameters.at(param::kMass),
                1000.0 * 6 * 700.0 * 3.14159265358979 * 0.05 * (0.0125 * 0.0125 - 0.012 * 0.012), 1.0e-6);
}

TEST(OpenRocketImport, ParachuteFollowsTheUsualConfiguration) {
    const auto with = [](const std::string& configuration) {
        return Import(test::With(Design(), "<deployevent>ejection</deployevent>",
                                 "<deployevent>ejection</deployevent><deploymentconfiguration configid=\"" + configuration +
                                     "\"><deployevent>apogee</deployevent></deploymentconfiguration>"));
    };
    EXPECT_FALSE(with("second").flight.ejectionDelay);
    EXPECT_TRUE(with("first").flight.ejectionDelay);
    const auto top = with("second");
    EXPECT_EQ(Named(top, "Chute").parameters.at(param::kOpensAt), 1.0);
    EXPECT_EQ(Named(with("first"), "Chute").parameters.at(param::kOpensAt), 0.0);
}

TEST(OpenRocketImport, ParachuteKeepsTheHeightWhereItOpens) {
    const auto rocket = Import(test::With(Design(), "<deployevent>ejection</deployevent>",
                                          "<deployevent>altitude</deployevent><deployaltitude>150.0</deployaltitude>"
                                          "<deploydelay>1.5</deploydelay>"));
    const auto& chute = Named(rocket, "Chute").parameters;
    EXPECT_EQ(chute.at(param::kOpensAt), 2.0);
    EXPECT_DOUBLE_EQ(chute.at(param::kOpenHeight), 150.0);
    EXPECT_DOUBLE_EQ(chute.at(param::kOpenDelay), 1.5);
    EXPECT_FALSE(Notes(rocket, "opens at the highest point"));
    EXPECT_FALSE(rocket.flight.ejectionDelay); // No parachute waits for the charge.
}

TEST(OpenRocketImport, TakesOverRailButtons) {
    auto text = Design();
    const std::string at = "<launchlug>";
    text.insert(text.find(at), R"(<railbutton>
        <name>Buttons</name>
        <instancecount>2</instancecount>
        <instanceseparation>0.15</instanceseparation>
        <angleoffset method="relative">180.0</angleoffset>
        <axialoffset method="top">0.05</axialoffset>
        <material type="bulk" density="1420.0">Delrin</material>
        <outerdiameter>0.0097</outerdiameter>
        <innerdiameter>0.008</innerdiameter>
        <height>0.0097</height>
        <baseheight>0.002</baseheight>
        <flangeheight>0.002</flangeheight>
        <screwmass>0.001</screwmass>
      </railbutton>)");
    const auto rocket = Import(text);
    EXPECT_TRUE(rocket.notes.empty()) << rocket.notes.front();
    const auto design = Built(rocket);
    ASSERT_EQ(design.buttons.size(), 2U);
    EXPECT_NEAR(design.buttons[1].position, 0.13, 1e-9);
    EXPECT_NEAR(design.buttons[0].position, 0.28, 1e-9);
    EXPECT_NEAR(design.buttons[0].outerRadius, 0.00485, 1e-9);
    // Two buttons of 582.1 mm3, each with a screw of 1 g
    EXPECT_NEAR(Named(rocket, "Buttons").parameters.at(param::kMass), 2.0 * (1.0 + 1.42e-3 * 582.11), 0.01);
}

TEST(OpenRocketImport, TakesOverMotorsSideBySide) {
    auto text = test::With(Design(), "<clusterconfiguration>single", "<clusterconfiguration>double");
    text = test::With(text, "<outerradius>0.0095<", "<outerradius>0.0055<");
    const auto rocket = Import(text);
    EXPECT_DOUBLE_EQ(Named(rocket, "Motor tube").parameters.at(param::kMotorTubes), 2.0);
    EXPECT_EQ(Built(rocket).MountOf(0).count, 2);
    EXPECT_FALSE(Notes(rocket, "group of motor tubes"));
    EXPECT_TRUE(rocket.flight.ejectionDelay);
}

/// A tube as a second stage. `motor` goes inside.
std::string WithBooster(const std::string& motor, const std::string& stage = {}) {
    return test::With(Design(), "</stage>",
                      "</stage><stage><name>Booster</name>" + stage +
                          "<subcomponents><bodytube><name>Second</name>"
                          "<length>0.1</length><thickness>0.0005</thickness><radius>auto</radius>"
                          "<material density=\"700.0\">Cardboard</material>" + motor +
                          "</bodytube></subcomponents></stage>");
}

std::string BoosterMotor(const std::string& configuration) {
    return "<motormount><overhang>0.0</overhang><motor configid=\"" + configuration +
           "\"><manufacturer>Test Works</manufacturer><designation>T10</designation><diameter>0.018</diameter>"
           "<delay>0.5</delay></motor></motormount>";
}

TEST(OpenRocketImport, StageWithoutAMotorStays) {
    const auto rocket = Import(WithBooster({}));
    EXPECT_TRUE(Notes(rocket, "stage without a motor stays"));
    EXPECT_NEAR(Built(rocket).BodyLength(), 0.48, 1e-9);
    EXPECT_EQ(Built(rocket).StageCount(), 1);
}

TEST(OpenRocketImport, StagesDropOffAndLightAsTheDesignSays) {
    // The usual rule: the ejection charge of the booster lights the next stage and pushes it off.
    auto rocket = Import(WithBooster(BoosterMotor("second")));
    const auto design = Built(rocket);
    ASSERT_EQ(design.StageCount(), 2);
    EXPECT_EQ(design.body[1].stage, 0);
    EXPECT_EQ(design.body[2].stage, 1);
    ASSERT_TRUE(rocket.flight.Plan(2));
    EXPECT_DOUBLE_EQ(rocket.flight.boosters[0].dropDelay, 0.5);
    EXPECT_DOUBLE_EQ(rocket.flight.boosters[0].lightDelay, 0.0);
    EXPECT_EQ(rocket.flight.ejectionDelay, 5.0);

    rocket = Import(WithBooster(BoosterMotor("second"), "<separationevent>burnout</separationevent>"
                                                        "<separationdelay>0.1</separationdelay>"));
    EXPECT_DOUBLE_EQ(rocket.flight.boosters[0].dropDelay, 0.1);
    EXPECT_DOUBLE_EQ(rocket.flight.boosters[0].lightDelay, 0.4);
    EXPECT_FALSE(Notes(rocket, "Check the delays"));

    rocket = Import(WithBooster(BoosterMotor("second"), "<separationevent>apogee</separationevent>"));
    EXPECT_TRUE(Notes(rocket, "Check the delays"));

    // The usual configuration has no motor for the booster.
    rocket = Import(WithBooster(BoosterMotor("first")));
    EXPECT_EQ(Built(rocket).StageCount(), 2);
    EXPECT_TRUE(rocket.flight.MotorOf(0));
    EXPECT_FALSE(rocket.flight.MotorOf(1));
    EXPECT_TRUE(Notes(rocket, "Booster has no motor"));
}

/// Two small rockets beside the main tube, as `kind` of group.
std::string WithSides(const std::string& kind, const std::string& settings, bool hasNose = true) {
    const std::string nose = "<nosecone><name>Side tip</name><material density=\"1000.0\">Plastic</material>"
                             "<length>0.04</length><thickness>0.001</thickness><shape>ogive</shape>"
                             "<shapeparameter>1.0</shapeparameter><aftradius>0.01</aftradius></nosecone>";
    return test::With(Design(), "<masscomponent>",
                      "<" + kind + "><name>Helpers</name><instancecount>2</instancecount>"
                          "<radiusoffset method=\"relative\">0.002</radiusoffset>"
                          "<angleoffset method=\"relative\">90.0</angleoffset>"
                          "<axialoffset method=\"bottom\">0.0</axialoffset>" + settings + "<subcomponents>" +
                          (hasNose ? nose : std::string()) +
                          "<bodytube><name>Side tube</name><length>0.1</length><thickness>0.0005</thickness>"
                          "<radius>0.01</radius><material density=\"700.0\">Cardboard</material>" +
                          BoosterMotor("second") + "</bodytube></subcomponents></" + kind + "><masscomponent>");
}

TEST(OpenRocketImport, TakesOverSideBoosters) {
    const auto rocket = Import(WithSides("parallelstage", "<separationevent>burnout</separationevent>"
                                                          "<separationdelay>0.4</separationdelay>"));
    const auto design = Built(rocket);
    ASSERT_EQ(design.sides.size(), 1U);
    const auto& side = design.sides[0];
    EXPECT_EQ(side.name, "Helpers");
    EXPECT_EQ(side.count, 2);
    EXPECT_TRUE(side.dropsOff);
    EXPECT_NEAR(side.position, 0.38 - 0.14, 1e-9);
    EXPECT_NEAR(side.distance, 0.0125 + 0.002 + 0.01, 1e-9);
    EXPECT_NEAR(side.turn, 0.5 * 3.14159265358979, 1e-9);
    ASSERT_NE(rocket.flight.SideMotor(0), nullptr);
    EXPECT_DOUBLE_EQ(rocket.flight.sides[0].dropDelay, 0.4);
    ASSERT_TRUE(rocket.flight.Plan(design));
}

TEST(OpenRocketImport, PodsStayOnTheRocket) {
    const auto design = Built(Import(WithSides("podset", {})));
    ASSERT_EQ(design.sides.size(), 1U);
    EXPECT_FALSE(design.sides[0].dropsOff);
    // Without a nose cone they count with their weight.
    const auto rocket = Import(WithSides("podset", {}, false));
    EXPECT_TRUE(Built(rocket).sides.empty());
    EXPECT_TRUE(Notes(rocket, "Helpers counts with its weight only"));
    EXPECT_NEAR(Named(rocket, "Helpers").parameters.at(param::kMass),
                1000.0 * 2 * 700.0 * 3.14159265358979 * 0.1 * (0.01 * 0.01 - 0.0095 * 0.0095), 1.0e-6);
}

TEST(OpenRocketImport, FinsKeepTheStiffnessOfTheirMaterial) {
    EXPECT_DOUBLE_EQ(Built(Import(Design())).fins[0].shearModulus, 138.0e6);
    const auto glass = Import(test::With(Design(), "density=\"170.0\">Balsa", "density=\"1850.0\">Fiberglass"));
    EXPECT_DOUBLE_EQ(Built(glass).fins[0].shearModulus, 4000.0e6);
    const auto unknown = Import(test::With(Design(), "density=\"170.0\">Balsa", "density=\"900.0\">Something"));
    EXPECT_DOUBLE_EQ(Built(unknown).fins[0].shearModulus, 0.0);
}

TEST(OpenRocketImport, TubesKeepTheStrengthOfTheirMaterial) {
    const auto design = Built(Import(Design()));
    const auto tube = std::ranges::find_if(design.body, [](const auto& s) { return s.foreRadius == s.aftRadius; });
    ASSERT_NE(tube, design.body.end());
    EXPECT_DOUBLE_EQ(tube->youngsModulus, 2.0e9);
    EXPECT_DOUBLE_EQ(tube->crushStrength, 11.0e6);
}

TEST(OpenRocketImport, NeedsANoseCone) {
    auto text = test::With(Design(), "<nosecone>", "<something>");
    text = test::With(text, "</nosecone>", "</something>");
    EXPECT_NE(document::ImportOpenRocket(text, {}).error.find("nose cone"), std::string::npos);
}

} // namespace
