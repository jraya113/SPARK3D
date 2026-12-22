#include "spark3d/simulation/study.hpp"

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
    s.material = MaterialLibrary().front();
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
    s.elementSize = 2.5;
    s.localSizes.push_back({6, {"face-1"}, 0.4});
    s.modes = 9;
    s.freeTemperature = 18.0;
    book.studies.push_back(s);
    book.active = 1;
    book.nextId = 7;
    return book;
}

TEST(StudyBookTest, SavingAndOpeningKeepsEverything) {
    const auto book = ExampleBook();
    const auto back = Parse(Serialize(book));
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value, book);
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

TEST(MaterialLibraryTest, EveryMaterialCanBeUsedInEveryStudy) {
    ASSERT_GE(MaterialLibrary().size(), 10U);
    for (const auto& m : MaterialLibrary()) {
        EXPECT_GT(m.youngMPa, 0.0) << m.name;
        EXPECT_GT(m.poisson, 0.0) << m.name;
        EXPECT_LT(m.poisson, 0.5) << m.name;
        EXPECT_GT(m.densityKgM3, 0.0) << m.name;
        EXPECT_GT(m.yieldMPa, 0.0) << m.name;
        EXPECT_GT(m.conductivityWmK, 0.0) << m.name;
        EXPECT_GT(m.expansionPerK, 0.0) << m.name;
        EXPECT_EQ(FindMaterial(m.name), &m);
    }
    EXPECT_EQ(FindMaterial("Unobtainium"), nullptr);
}

} // namespace
