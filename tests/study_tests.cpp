#include "spark3d/simulation/study.hpp"
#include "spark3d/simulation/weld_check.hpp"

#include <gtest/gtest.h>

namespace {

using namespace spark3d::simulation;

StudyBook ExampleBook() {
    StudyBook book;
    Study s;
    s.id = 1;
    s.name = "Bracket \"A\"";
    s.kind = StudyKind::HeatStress;
    s.bodyId = "body-7";
    s.material = {"Test Steel", 205000.0, 0.29, 7850.0, 250.0, 50.0, 12.0e-6};
    Support pin;
    pin.id = 2;
    pin.name = "Pin 1";
    pin.kind = SupportKind::Pin;
    pin.faceIds = {"face-1", "face-2"};
    pin.holdsAxial = false;
    pin.holdsTurning = true;
    s.supports.push_back(pin);
    Support moved;
    moved.id = 3;
    moved.name = "Moved";
    moved.kind = SupportKind::Displacement;
    moved.faceIds = {"face-3"};
    moved.displacement = {0.5, std::nullopt, -0.0625};
    s.supports.push_back(moved);
    Load air;
    air.id = 4;
    air.name = "Air";
    air.kind = LoadKind::Convection;
    air.faceIds = {"face-4"};
    air.magnitude = 12.5;
    air.ambient = -5.0;
    s.loads.push_back(air);
    Load force;
    force.id = 5;
    force.name = "Force 1";
    force.faceIds = {"face-5"};
    force.magnitude = 1.0e6;
    force.along = LoadDirection::Vector;
    force.direction = {0.1, 0.2, 0.3};
    s.loads.push_back(force);
    Load spot;
    spot.id = 7;
    spot.name = "R1";
    spot.kind = LoadKind::HeatSpot;
    spot.faceIds = {"face-6"};
    spot.magnitude = 0.25;
    spot.at = {1.5, -2.5, 1.6};
    spot.diameter = 3.25;
    s.loads.push_back(spot);
    s.elementSize = 2.5;
    s.localSizes.push_back({6, {"face-1"}, 0.4});
    s.leftOutHoles = 1.5;
    s.modes = 9;
    s.welds = {WeldCode::Aisc, 551.0, true};
    s.freeTemperature = 18.0;
    s.printing.on = true;
    s.printing.up = {0.0, -1.0, 0.5};
    s.printing.layerStiffness = 0.9;
    s.printing.layerStrength = 0.7;
    s.printing.layerShear = 0.5;
    s.printing.infill = 0.15;
    s.printing.pattern = InfillPattern::Gyroid;
    s.printing.infillAngle = 30.0;
    s.printing.wall = 1.2;
    s.printing.topAndBottom = 1.0;
    s.printing.denser = EmptyPlan({{0.0, 0.0, 0.0}, {30.0, 20.0, 10.0}}, 0.15, 0.7);
    s.printing.denser.levels[1000] = 2;
    book.studies.push_back(s);
    book.active = 1;
    book.nextId = 8;
    return book;
}

TEST(StudyBookTest, SavingAndOpeningKeepsEverything) {
    const auto book = ExampleBook();
    const auto back = Parse(Serialize(book));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value, book);

    auto rocket = book;
    rocket.studies.front().rocketId = "feature_3";
    const auto flown = Parse(Serialize(rocket));
    ASSERT_TRUE(flown) << flown.error;
    EXPECT_EQ(flown.value, rocket);
    EXPECT_FALSE(flown.value == book);
}

Study ExampleOfParts() {
    Study s = ExampleBook().studies[0];
    s.printing = {};
    s.material.breakMPa = 400.0;
    s.material.breakStretch = 0.25;
    s.others = {{"body-8", s.material}, {"body-9", s.material}};
    s.others[1].material.name = "Brass";
    s.contact = ContactKind::Touching;
    s.friction = 0.15;
    s.contacts = {{8, "Contact 1", ContactKind::Sliding, {"body-9", "body-7"}, 0.0}};
    s.contactGap = 0.25;
    s.largeMovement = true;
    s.yields = true;
    s.loads[0].faceIds = {FaceKey(s, "body-8", "face-4"), FaceKey(s, "body-7", "face-4")};
    Load heat;
    heat.id = 9;
    heat.name = "Chip";
    heat.kind = LoadKind::HeatSource;
    heat.magnitude = 2.0;
    heat.bodyId = "body-8";
    s.loads.push_back(heat);
    return s;
}

TEST(StudyBookTest, SavesStudiesOfSeveralParts) {
    auto book = ExampleBook();
    book.studies[0] = ExampleOfParts();
    book.nextId = 10;
    const auto back = Parse(Serialize(book));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value, book);
}

TEST(WeldCheckTest, ReadsTheStrengthOfAFillerFromItsName) {
    EXPECT_EQ(FillerStrength("E7018"), 482.0);
    EXPECT_EQ(FillerStrength("ER70S-6"), 482.0);
    EXPECT_EQ(FillerStrength("AWS E8018-C1"), 551.0);
    EXPECT_EQ(FillerStrength("E11018-M"), 758.0);
    EXPECT_EQ(FillerStrength("E70"), 482.0);
    for (const char* other : {"", "E 42 4 B", "G 42 4 M21 3Si1", "ER308L", "ER4043", "WELD"}) {
        EXPECT_EQ(FillerStrength(other), std::nullopt) << other;
    }
}

TEST(StudyPartsTest, FacesOfOtherPartsNameTheirBody) {
    const auto s = ExampleOfParts();
    EXPECT_EQ(FaceKey(s, "body-7", "face-4"), "face-4");
    const auto key = FaceKey(s, "body-8", "face-4");
    EXPECT_EQ(BodyAndFace(s, key).bodyId, "body-8");
    EXPECT_EQ(BodyAndFace(s, key).faceId, "face-4");
    EXPECT_EQ(BodyAndFace(s, "face-4").bodyId, "body-7");
    EXPECT_EQ(BodyAndFace(s, "body-88/face/1").bodyId, "body-7");
}

TEST(StudyPartsTest, APairHasItsOwnContactOrTheUsualOne) {
    const auto s = ExampleOfParts();
    EXPECT_EQ(ContactBetween(s, 0, 2).kind, ContactKind::Sliding);
    EXPECT_EQ(ContactBetween(s, 2, 0).kind, ContactKind::Sliding);
    EXPECT_EQ(ContactBetween(s, 0, 1).kind, ContactKind::Touching);
    EXPECT_EQ(ContactBetween(s, 0, 1).friction, 0.15);
}

TEST(StudyPartsTest, APartLeavesWithAllThatBelongsToIt) {
    auto s = ExampleOfParts();
    SetBodies(s, {"body-9", "body-7"});
    EXPECT_EQ(BodiesOf(s), (std::vector<std::string>{"body-7", "body-9"}));
    EXPECT_EQ(s.loads[0].faceIds, std::vector<std::string>{"face-4"});
    EXPECT_TRUE(s.loads.back().bodyId.empty());
    EXPECT_EQ(s.contacts.size(), 1U);
    SetBodies(s, {"body-7"});
    EXPECT_TRUE(s.contacts.empty());
    SetBodies(s, {});
    EXPECT_EQ(s.bodyId, "body-7");
}

TEST(StudyPartsTest, FacesKeepTheirBodyWhenAnotherOneBecomesTheMainOne) {
    auto s = ExampleOfParts();
    const auto material = s.others[0].material;
    s.supports = {{50, "Fixed", SupportKind::Fixed, {FaceKey(s, "body-8", "face-4"), "face-4"}, true, true, false, {}}};
    SetBodies(s, {"body-8", "body-20"});
    EXPECT_EQ(s.bodyId, "body-8");
    EXPECT_EQ(s.material, material);
    ASSERT_EQ(s.others.size(), 1U);
    EXPECT_EQ(s.others[0].bodyId, "body-20");
    EXPECT_EQ(s.others[0].material, material);
    EXPECT_EQ(s.supports[0].faceIds, std::vector<std::string>{"face-4"});
}

TEST(StudyBookTest, RejectsWhatIsNotAStudyBook) {
    EXPECT_FALSE(Parse(""));
    EXPECT_FALSE(Parse("[1,2]"));
    EXPECT_FALSE(Parse("{\"version\": 999, \"studies\": []}"));
    EXPECT_FALSE(Parse("{\"version\": 1, \"studies\": [{\"id\": \"x\"}]}"));
}

TEST(StudyBookTest, UndoAndRedo) {
    StudyEditor editor;
    EXPECT_FALSE(editor.Undo());
    editor.Set(ExampleBook());
    editor.Set(ExampleBook()); // The same again is no step.
    auto next = editor.Get();
    next.studies[0].name = "Other";
    editor.Set(next);
    ASSERT_TRUE(editor.Undo());
    EXPECT_EQ(editor.Get(), ExampleBook());
    ASSERT_TRUE(editor.Undo());
    EXPECT_FALSE(editor.CanUndo());
    ASSERT_TRUE(editor.Redo());
    ASSERT_TRUE(editor.Redo());
    EXPECT_EQ(editor.Get(), next);
    EXPECT_FALSE(editor.CanRedo());
}

TEST(StudyBookTest, ShowingAnotherStudyIsNoUndoStep) {
    StudyEditor editor;
    auto book = ExampleBook();
    Study second = book.studies[0];
    second.id = 20;
    book.studies.push_back(second);
    editor.Set(book);
    editor.Activate(20);
    EXPECT_EQ(editor.Get().active, 20);
    editor.Activate(99); // There is no such study.
    EXPECT_EQ(editor.Get().active, 20);
    ASSERT_TRUE(editor.Undo());
    EXPECT_FALSE(editor.CanUndo());
}

TEST(StudyBookTest, SaysWhatIsMissing) {
    Study s;
    EXPECT_FALSE(MissingInput(s).empty());
    s = ExampleBook().studies[0];
    EXPECT_EQ(MissingInput(s), "");
    s.loads.clear();
    EXPECT_FALSE(MissingInput(s).empty());
    s.kind = StudyKind::Vibration; // Needs no loads
    EXPECT_EQ(MissingInput(s), "");
}

TEST(StudyBookTest, SaysWhichValueOfTheMaterialIsMissing) {
    const Study complete = ExampleBook().studies[0]; // Heat and stress
    Study s = complete;
    s.material.expansionPerK = 0.0;
    EXPECT_NE(MissingInput(s).find("thermal expansion of Test Steel"), std::string::npos) << MissingInput(s);
    s.kind = StudyKind::Heat; // Nothing has to grow
    EXPECT_EQ(MissingInput(s), "");
    s.material.conductivityWmK = 0.0;
    EXPECT_NE(MissingInput(s).find("thermal conductivity"), std::string::npos) << MissingInput(s);
    s = complete;
    s.material.youngMPa = 0.0;
    EXPECT_NE(MissingInput(s).find("stiffness"), std::string::npos) << MissingInput(s);
    s = complete;
    s.kind = StudyKind::Vibration;
    s.material.densityKgM3 = 0.0;
    EXPECT_NE(MissingInput(s).find("density"), std::string::npos) << MissingInput(s);
}

TEST(StudyMaterialTest, TakesTheValuesOfTheLibrary) {
    const auto* known = spark3d::materials::Find("Aluminum 6061-T6");
    ASSERT_NE(known, nullptr);
    const Material m = FromLibrary(*known);
    EXPECT_EQ(m.name, known->name);
    EXPECT_EQ(m.youngMPa, known->youngsModulus);
    EXPECT_EQ(m.poisson, known->poissonRatio);
    EXPECT_EQ(m.densityKgM3, known->density);
    EXPECT_EQ(m.yieldMPa, known->yieldStrength);
    EXPECT_EQ(m.conductivityWmK, known->conductivity);
    EXPECT_EQ(m.expansionPerK, known->expansion);
}

TEST(StudyMaterialTest, OnlyABrittleMaterialUsesItsTensileStrength) {
    spark3d::materials::Material known;
    known.name = "Test";
    known.category = "Glass";
    known.tensileStrength = 30.0;
    EXPECT_EQ(FromLibrary(known).yieldMPa, 30.0);
    known.category = "Steel";
    EXPECT_EQ(FromLibrary(known).yieldMPa, 0.0) << "it would yield before";
    EXPECT_EQ(FromLibrary(known).youngMPa, 0.0) << "not known";
    EXPECT_EQ(FromLibrary(known).poisson, 0.3);
}

TEST(StudyMaterialTest, EveryMaterialOfTheLibraryIsUsableOrSaysWhatItLacks) {
    Study s = ExampleBook().studies[0];
    s.kind = StudyKind::Vibration;
    int usable = 0;
    for (const auto& known : spark3d::materials::Library()) {
        s.material = FromLibrary(known);
        const std::string missing = MissingInput(s);
        EXPECT_EQ(missing.empty(), known.youngsModulus.has_value()) << known.name << ": " << missing;
        usable += missing.empty() ? 1 : 0;
    }
    EXPECT_GT(usable, 400);
}

} // namespace
