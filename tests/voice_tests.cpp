#include "spark3d/services/voice/audio.hpp"
#include "spark3d/services/voice/spoken_command.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace {

using json = nlohmann::json;
using namespace spark3d::services::voice;
using Action = SpokenCommand::Action;

SpokenCommand One(const std::string& text) {
    const auto commands = ParseSpeech(text);
    EXPECT_EQ(commands.size(), 1U) << text;
    if (commands.empty()) {
        return {};
    }
    EXPECT_EQ(commands[0].problem, "") << text;
    return commands[0];
}

/// The arguments of a shape or a feature.
json Arguments(const std::string& text) {
    const auto command = One(text);
    EXPECT_TRUE(command.action == Action::Draw || command.action == Action::AddFeature) << text;
    return command.arguments.empty() ? json::object() : json::parse(command.arguments);
}

TEST(SpokenCommandTest, StartsASketchOnThePlaneThatIsSaid) {
    for (const auto* text : {"Start a sketch on the X-Z plane.", "start a sketch on the x z plane", "New sketch on XZ", "Create sketch on the front plane",
                             "Please start a sketch on the ex zee plain", "Can you start a sketch on the ZX plane?"}) {
        const auto command = One(text);
        EXPECT_EQ(command.action, Action::StartSketch) << text;
        EXPECT_EQ(command.name, "XZ") << text;
    }
    EXPECT_EQ(One("Start a sketch on the XY plane").name, "XY");
    EXPECT_EQ(One("Sketch on the Y-Z plane").name, "YZ");
    EXPECT_EQ(One("Sketch on the top face").name, "top");
    EXPECT_EQ(One("Start a sketch on this face").name, "");
    EXPECT_NE(ParseSpeech("Start a sketch").at(0).problem, "");
    EXPECT_EQ(One("Finish sketch.").action, Action::FinishSketch);
    EXPECT_EQ(One("Exit the sketch").action, Action::FinishSketch);
    EXPECT_EQ(One("Cancel sketch").action, Action::CancelSketch);
}

TEST(SpokenCommandTest, ReadsNumbersAndUnits) {
    const auto width = [](const std::string& text) { return Arguments(text).at("width").get<double>(); };
    EXPECT_DOUBLE_EQ(width("rectangle forty by twenty five"), 40.0);
    EXPECT_DOUBLE_EQ(width("rectangle 1.5 by 2 inches"), 38.1);
    EXPECT_DOUBLE_EQ(width("Rectangle, 40 x 25 mm"), 40.0);
    EXPECT_DOUBLE_EQ(width("Rectangle 40x25"), 40.0);
    EXPECT_DOUBLE_EQ(width("rectangle one hundred and twenty by fifty"), 120.0);
    EXPECT_DOUBLE_EQ(width("rectangle twelve point two five by 3"), 12.25);
    EXPECT_DOUBLE_EQ(width("rectangle 1,250 by 300"), 1250.0);
    EXPECT_DOUBLE_EQ(width("rectangle two and a half inches by 3 inches"), 63.5);
    EXPECT_DOUBLE_EQ(width("rectangle 4 centimeters by 2 centimeters"), 40.0);
    EXPECT_DOUBLE_EQ(width("rectangle three quarters of an inch by 1 inch"), 19.05);
    EXPECT_DOUBLE_EQ(width("rectangle 1/2 inch by 1 inch"), 12.7);
    EXPECT_DOUBLE_EQ(width("rectangle 1 1/2 inches by 1 inch"), 38.1);
    // Recognizers write small number words as other words.
    EXPECT_DOUBLE_EQ(Arguments("Fillet all edges to millimeters").at("radius").get<double>(), 2.0);
}

TEST(SpokenCommandTest, DrawsShapes) {
    EXPECT_EQ(Arguments("Draw a rectangle 40 by 25"), json({{"kind", "rectangle"}, {"center", {0.0, 0.0}}, {"width", 40.0}, {"height", 25.0}}));
    EXPECT_EQ(Arguments("Rectangle 40 by 25 with a corner at 5, 6"), json({{"kind", "rectangle"}, {"corner", {5.0, 6.0}}, {"width", 40.0}, {"height", 25.0}}));
    EXPECT_EQ(Arguments("Rectangle, width 40, height 25"), json({{"kind", "rectangle"}, {"center", {0.0, 0.0}}, {"width", 40.0}, {"height", 25.0}}));
    EXPECT_EQ(Arguments("square 30 at 10, minus 5"), json({{"kind", "rectangle"}, {"center", {10.0, -5.0}}, {"width", 30.0}, {"height", 30.0}}));
    EXPECT_EQ(Arguments("Draw a circle with a diameter of 12.5 at 10,5"), json({{"kind", "circle"}, {"center", {10.0, 5.0}}, {"diameter", 12.5}}));
    EXPECT_EQ(Arguments("Circle radius 5 at 10, 5"), json({{"kind", "circle"}, {"center", {10.0, 5.0}}, {"diameter", 10.0}}));
    EXPECT_EQ(Arguments("Draw a 20 millimeter circle"), json({{"kind", "circle"}, {"center", {0.0, 0.0}}, {"diameter", 20.0}}));
    EXPECT_EQ(Arguments("line from 0, 0 to 40, 0"), json({{"kind", "line"}, {"from", {0.0, 0.0}}, {"to", {40.0, 0.0}}}));
    EXPECT_EQ(Arguments("line 20 up"), json({{"kind", "line"}, {"length", 20.0}, {"direction", "up"}}));
    EXPECT_EQ(Arguments("slot 40 by 8"), json({{"kind", "slot"}, {"from", {-16.0, 0.0}}, {"to", {16.0, 0.0}}, {"width", 8.0}}));
    const auto hexagon = Arguments("hexagon, 20 across flats");
    EXPECT_EQ(hexagon.at("sides"), 6);
    EXPECT_NEAR(hexagon.at("corner").at(0).get<double>(), 11.547, 0.001);
    EXPECT_EQ(One("Close the shape").action, Action::CloseShape);
    EXPECT_NE(ParseSpeech("Draw a circle").at(0).problem, "");
    EXPECT_NE(ParseSpeech("Rectangle 40").at(0).problem, "");
}

TEST(SpokenCommandTest, BuildsFeatures) {
    EXPECT_EQ(Arguments("Extru 10 mm."), json({{"type", "ExtrudeSketch"}, {"distance", 10.0}}));
    EXPECT_EQ(Arguments("Extrude 10 mm."), json({{"type", "ExtrudeSketch"}, {"distance", 10.0}}));
    EXPECT_EQ(Arguments("extrude twenty both sides"), json({{"type", "ExtrudeSketch"}, {"distance", 20.0}, {"side", "BothSides"}}));
    EXPECT_EQ(Arguments("extrude 20 with a taper of 5 degrees"), json({{"type", "ExtrudeSketch"}, {"distance", 20.0}, {"taperDeg", 5.0}}));
    EXPECT_EQ(Arguments("Cut 5 millimeters deep"), json({{"type", "ExtrudeSketch"}, {"operation", "Cut"}, {"distance", 5.0}}));
    EXPECT_EQ(Arguments("Cut through all"), json({{"type", "ExtrudeSketch"}, {"operation", "Cut"}, {"extent", "ThroughAll"}}));
    EXPECT_EQ(Arguments("Revolve"), json({{"type", "RevolveSketch"}, {"angleDeg", 360.0}, {"axisLine", "V"}}));
    EXPECT_EQ(Arguments("Revolve 180 degrees around the x axis"), json({{"type", "RevolveSketch"}, {"angleDeg", 180.0}, {"axisLine", "U"}}));
    EXPECT_EQ(Arguments("Fillet all edges 2 millimeters"), json({{"type", "Fillet"}, {"radius", 2.0}, {"edges", "all"}}));
    EXPECT_EQ(Arguments("Fillate 2 mm."), json({{"type", "Fillet"}, {"radius", 2.0}, {"edges", "selected"}}));
    EXPECT_EQ(Arguments("Chamfer the top edges 1.5"), json({{"type", "Chamfer"}, {"distance", 1.5}, {"edges", "top"}}));
    EXPECT_EQ(Arguments("Chamfer the front edges 1 mm"), json({{"type", "Chamfer"}, {"distance", 1.0}, {"edges", "front"}}));
    EXPECT_EQ(Arguments("Fillet the side edges 3"), json({{"type", "Fillet"}, {"radius", 3.0}, {"edges", "vertical"}}));
    EXPECT_EQ(Arguments("Shell 2, open at the top"), json({{"type", "Shell"}, {"thickness", -2.0}, {"faces", "top"}}));
    EXPECT_EQ(Arguments("Drill a hole 6 mm in diameter through all"),
              json({{"type", "Hole"}, {"diameter", 6.0}, {"throughAll", true}, {"face", "selected"}, {"offsetU", 0.0}, {"offsetV", 0.0}}));
    EXPECT_EQ(Arguments("hole, diameter 8, 12 deep, in the top face at 10, 5"),
              json({{"type", "Hole"}, {"diameter", 8.0}, {"depth", 12.0}, {"face", "top"}, {"offsetU", 10.0}, {"offsetV", 5.0}}));
    EXPECT_EQ(Arguments("Pull the top face 5"), json({{"type", "PushPullFace"}, {"offset", 5.0}, {"face", "top"}}));
    EXPECT_EQ(Arguments("Push the front face in by 3"), json({{"type", "PushPullFace"}, {"offset", -3.0}, {"face", "front"}}));
    EXPECT_EQ(Arguments("Create a box 40 by 30 by 10"), json({{"type", "Box"}, {"dx", 40.0}, {"dy", 30.0}, {"dz", 10.0}}));
    EXPECT_EQ(Arguments("Make a cylinder, diameter 20, height 40"), json({{"type", "Cylinder"}, {"radius", 10.0}, {"height", 40.0}}));
    EXPECT_EQ(Arguments("Mirror on the YZ plane"), json({{"type", "Mirror"}, {"plane", "YZ"}, {"repeat", "last"}}));
    EXPECT_EQ(Arguments("Circular pattern, 6 copies around Z"), json({{"type", "PatternCircular"}, {"count", 6.0}, {"angleDeg", 360.0}, {"axis", "Z"}, {"repeat", "last"}}));
    EXPECT_EQ(Arguments("Rectangular pattern 3 by 2, spacing 20 by 15"),
              json({{"type", "PatternRectangular"}, {"countX", 3.0}, {"spacingX", 20.0}, {"countY", 2.0}, {"spacingY", 15.0}, {"axis", "X"}, {"axis2", "Y"}, {"repeat", "last"}}));
    EXPECT_NE(ParseSpeech("Extrude").at(0).problem, "");
}

TEST(SpokenCommandTest, SplitsSeveralCommands) {
    const auto commands = ParseSpeech("Extrude ten millimeters, then fillet all edges two millimeters and undo. Front view.");
    ASSERT_EQ(commands.size(), 4U);
    EXPECT_EQ(commands[0].action, Action::AddFeature);
    EXPECT_EQ(commands[1].action, Action::AddFeature);
    EXPECT_EQ(commands[2].action, Action::Undo);
    EXPECT_EQ(commands[3].action, Action::View);
    EXPECT_EQ(commands[0].heard, "extrude 10");
    for (const auto* text : {"Sketch on the front face, circle diameter twenty at minus fifteen, zero, then cut four millimeters deep",
                             "Sketch on the front face, a circle, diameter 20, at -15, 0. Cut 4 deep.", "Start a sketch on the front face circle diameter 20 at -15, 0 and cut 4 deep"}) {
        const auto three = ParseSpeech(text);
        ASSERT_EQ(three.size(), 3U) << text;
        EXPECT_EQ(three[0].name, "front") << text;
        EXPECT_EQ(json::parse(three[1].arguments), json({{"kind", "circle"}, {"center", {-15.0, 0.0}}, {"diameter", 20.0}})) << text;
    }
    // A pause is not the end, and a recognizer may write a phrase twice.
    EXPECT_EQ(Arguments("Shell 2. Open at the top."), Arguments("Shell 2, open at the top"));
    EXPECT_EQ(Arguments("Hexagon. 20 across flats."), Arguments("Hexagon, 20 across flats"));
    EXPECT_EQ(Arguments("Rectangle 60 by 40. Rectangle 60 by 40."), Arguments("Rectangle 60 by 40"));
    EXPECT_EQ(ParseSpeech("Undo. Undo.").size(), 2U);
    EXPECT_EQ(Arguments("Flay all edges 2 mm"), Arguments("Fillet all edges 2 mm"));
    EXPECT_TRUE(ParseSpeech("").empty());
    EXPECT_TRUE(ParseSpeech(" ... ").empty());
}

TEST(SpokenCommandTest, EditsAndLooks) {
    EXPECT_EQ(One("Undo!").action, Action::Undo);
    EXPECT_EQ(One("Scratch that").action, Action::Undo);
    EXPECT_EQ(One("Redo").action, Action::Redo);
    EXPECT_EQ(One("Start a new part").action, Action::NewPart);
    EXPECT_EQ(One("New part").action, Action::NewPart);
    EXPECT_EQ(One("Delete that").action, Action::DeleteLast);
    EXPECT_EQ(One("Delete fillet 1").action, Action::Delete);
    EXPECT_EQ(One("Delete fillet 1").name, "fillet 1");
    const auto change = One("Change the diameter of hole one to eight");
    EXPECT_EQ(change.action, Action::ChangeValue);
    EXPECT_EQ(change.name, "diameter of hole 1");
    EXPECT_DOUBLE_EQ(change.value, 8.0);
    EXPECT_EQ(One("Set width to sixty").name, "width");
    EXPECT_EQ(One("Show top view").name, "top");
    EXPECT_EQ(One("Look from the left").name, "left");
    EXPECT_EQ(One("Isometric view").name, "home");
    EXPECT_EQ(One("Zoom all").name, "fit");
    EXPECT_EQ(One("Select the top face").action, Action::Select);
    EXPECT_EQ(One("Save").action, Action::Save);
    EXPECT_EQ(One("OK").action, Action::Accept);
    EXPECT_EQ(One("Cancel").action, Action::Cancel);
    EXPECT_EQ(One("Stop listening").action, Action::StopListening);
    EXPECT_EQ(One("Open the materials").action, Action::Unknown);
    EXPECT_EQ(One("Open the materials").name, "materials");
}

TEST(SpokenCommandTest, UnderstandsItsOwnExamples) {
    for (const auto& group : ExamplesOfSpeech()) {
        for (const auto* example : group.examples) {
            const auto command = One(example);
            if (std::string(example) != "Materials") {
                EXPECT_NE(command.action, Action::Unknown) << example;
            }
        }
    }
}

std::vector<std::int16_t> Sound(double seconds, double loudness, double hertz = 300.0) {
    std::vector<std::int16_t> out(static_cast<std::size_t>(seconds * kSpeechRateHz));
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<std::int16_t>(32767.0 * loudness * std::sin(2.0 * std::numbers::pi * hertz * static_cast<double>(i) / kSpeechRateHz));
    }
    return out;
}

TEST(AudioTest, FindsPhrasesBetweenSilences) {
    PhraseDetector detector;
    EXPECT_FALSE(detector.Add(Sound(1.0, 0.001)));
    EXPECT_FALSE(detector.Add(Sound(0.04, 0.5))) << "A click is not speech";
    EXPECT_FALSE(detector.Add(Sound(1.0, 0.001)));
    EXPECT_FALSE(detector.Add(Sound(1.5, 0.2)));
    EXPECT_TRUE(detector.IsSpeaking());
    EXPECT_FALSE(detector.Add(Sound(0.3, 0.001))) << "A short pause belongs to the phrase";
    EXPECT_FALSE(detector.Add(Sound(0.5, 0.2)));
    const auto phrase = detector.Add(Sound(1.0, 0.001));
    ASSERT_TRUE(phrase);
    // The speech, a little before it and the silence that ended it.
    EXPECT_NEAR(static_cast<double>(phrase->size()) / kSpeechRateHz, 2.3 + 0.3 + 0.7, 0.1);
    EXPECT_FALSE(detector.IsSpeaking());

    EXPECT_FALSE(detector.Add(Sound(1.0, 0.2)));
    EXPECT_TRUE(detector.Finish()) << "Switching the microphone off ends the phrase";
    EXPECT_FALSE(detector.Finish());
}

TEST(AudioTest, GetsUsedToASteadyNoise) {
    PhraseDetector detector;
    (void)detector.Add(Sound(20.0, 0.02));
    EXPECT_FALSE(detector.IsSpeaking());
    (void)detector.Add(Sound(0.5, 0.3));
    EXPECT_TRUE(detector.IsSpeaking());
}

TEST(AudioTest, ConvertsAnyMicrophone) {
    for (const int rate : {8000, 16000, 44100, 48000}) {
        // One second of a 200 Hz tone in stereo, in uneven pieces.
        std::vector<float> input;
        for (int i = 0; i < rate; ++i) {
            const auto value = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 200.0 * i / rate));
            input.insert(input.end(), {value, value});
        }
        AudioConverter converter(rate, 2, SampleFormat::Float);
        const auto* bytes = reinterpret_cast<const char*>(input.data());
        const std::size_t size = input.size() * sizeof(float);
        std::vector<std::int16_t> out;
        for (std::size_t at = 0; at < size; at += 1001) {
            const auto part = converter.Convert(bytes + at, std::min<std::size_t>(1001, size - at));
            out.insert(out.end(), part.begin(), part.end());
        }
        EXPECT_NEAR(static_cast<double>(out.size()), 16000.0, 3.0) << rate;
        int crossings = 0;
        int peak = 0;
        for (std::size_t i = 1; i < out.size(); ++i) {
            crossings += (out[i - 1] < 0) != (out[i] < 0) ? 1 : 0;
            peak = std::max(peak, std::abs(static_cast<int>(out[i])));
        }
        EXPECT_NEAR(crossings, 400, 3) << rate;
        EXPECT_NEAR(peak, 16383, 300) << rate;
    }
}

} // namespace
