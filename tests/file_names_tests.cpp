// The endings of SPARK3D's own files, and files that were renamed to the new endings.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/linked_parts.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/file_names.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::document;
using namespace spark3d::package;

class FileNamesTest : public spark3d::tests::SketchModelTest {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_names_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
    }
    void TearDown() override { fs::remove_all(folder); }

    void Touch(const char* name) const { std::ofstream(folder / name) << "x"; }

    fs::path folder;
};

} // namespace

TEST_F(FileNamesTest, TheEndingSaysTheKindInCapitalAndSmallLetters) {
    EXPECT_EQ(OwnFileOf("a.SPARK"), OwnFile::Any) << "only the content says it";
    EXPECT_EQ(OwnFileOf("a.spark"), OwnFile::Any);
    EXPECT_EQ(OwnFileOf("folder.d/a.Sparks"), OwnFile::Assembly);
    EXPECT_EQ(OwnFileOf("a.sparkd"), OwnFile::Drawing);
    EXPECT_EQ(OwnFileOf("a.SPARKP"), OwnFile::Presentation);
    EXPECT_EQ(OwnFileOf("a.spark3d"), OwnFile::Model);
    EXPECT_EQ(OwnFileOf("a.SPARK3DDRAW"), OwnFile::Drawing);
    EXPECT_EQ(OwnFileOf("a.spark3dshow"), OwnFile::Presentation);
    for (const char* other : {"a.step", "a.sparkle", "a", "spark", "a.spark/b", "a.spark.bak", ""}) {
        EXPECT_EQ(OwnFileOf(other), OwnFile::None) << other;
    }
    EXPECT_TRUE(HasOldEnding("a.Spark3D"));
    EXPECT_TRUE(HasOldEnding("a.spark3ddraw"));
    EXPECT_TRUE(HasOldEnding("a.SPARKD"));
    EXPECT_FALSE(HasOldEnding("a.SPARK"));
    EXPECT_FALSE(HasOldEnding("a.step"));
}

TEST_F(FileNamesTest, AnOldNameLeadsToTheRenamedFile) {
    EXPECT_EQ(PresentFile(folder / "pin.spark3d"), folder / "pin.spark3d") << "nothing is there";
    Touch("pin.SPARK");
    Touch("press.sparks");
    Touch("plan.SPARKD");
    Touch("show.SPARKP");
    EXPECT_TRUE(fs::equivalent(PresentFile(folder / "pin.spark3d"), folder / "pin.SPARK"));
    EXPECT_TRUE(fs::equivalent(PresentFile(folder / "press.spark3d"), folder / "press.sparks"));
    EXPECT_TRUE(fs::equivalent(PresentFile(folder / "plan.spark3ddraw"), folder / "plan.SPARKD"));
    EXPECT_TRUE(fs::equivalent(PresentFile(folder / "show.spark3dshow"), folder / "show.SPARKP"));
    EXPECT_EQ(PresentFile(folder / "plan.spark3d"), folder / "plan.spark3d") << "a drawing is no part";
    Touch("pin.spark3d");
    EXPECT_EQ(PresentFile(folder / "pin.spark3d"), folder / "pin.spark3d") << "the file that is meant comes first";
}

TEST_F(FileNamesTest, AFileOfAnotherKindIsNotTheRenamedOne) {
    Box(10, 10, 10);
    ASSERT_TRUE(SaveDocument(session.ExportState(), folder / "press.SPARK"));
    ASSERT_TRUE(SaveSheetFile({}, folder / "press Drawing.SPARK"));
    EXPECT_EQ(OwnFileAt(folder / "press.SPARK"), OwnFile::Part);
    EXPECT_EQ(OwnFileAt(folder / "press Drawing.SPARK"), OwnFile::Drawing);
    EXPECT_EQ(PresentFile(folder / "press.SPARKD"), folder / "press Drawing.SPARK");
    EXPECT_EQ(PresentFile(folder / "press.spark3ddraw"), folder / "press Drawing.SPARK");
    EXPECT_EQ(PresentFile(folder / "press.SPARKS"), folder / "press.SPARKS") << "the part is no assembly";
    EXPECT_EQ(PresentFile(folder / "press.spark3d"), folder / "press.SPARK");
    EXPECT_EQ(OwnFileAt(folder / "nothing.SPARK"), OwnFile::Any);
}

TEST_F(FileNamesTest, AssembliesFindTheirRenamedParts) {
    const auto old = folder / "pin.spark3d";
    Box(10, 10, 10);
    EXPECT_EQ(KindOf(session.ExportState()), Kind::Part);
    ASSERT_TRUE(SaveDocument(session.ExportState(), old));

    ComponentLibrary library;
    const auto part = library.Load(ComponentFileName(old));
    ASSERT_TRUE(IsUsable(*part)) << part->error;
    const auto assembly = AssembleInPlace({part}, LengthUnit::Millimeter);
    ASSERT_TRUE(assembly) << assembly.error;
    EXPECT_EQ(KindOf(assembly.value), Kind::Assembly);
    const auto file = folder / "press.SPARKS";
    ASSERT_TRUE(SaveDocument(assembly.value, file));

    fs::rename(old, folder / "pin.SPARK");
    // One that is open, and one that is opened later
    EXPECT_TRUE(IsUsable(*library.Load(ComponentFileName(old))));
    ComponentLibrary later;
    const auto state = LoadDocument(file);
    ASSERT_TRUE(state) << state.error;
    DocumentSession whole;
    ASSERT_TRUE(whole.LoadState(state.value).ok);
    EXPECT_TRUE(whole.ReloadComponents(later).ok);
    ASSERT_EQ(whole.ListBodies().size(), 1u);
    EXPECT_NEAR(whole.ListBodies()[0].volume, 1000.0, 1e-6);

    EXPECT_EQ(OwnFileAt(folder / "pin.SPARK"), OwnFile::Part);
    EXPECT_EQ(OldNamesOf("a.b/pin.SPARK").front(), "a.b/pin.SPARKS");
    EXPECT_EQ(OldNamesOf("press.sparkd").back(), "press.spark3dshow");
    EXPECT_TRUE(OldNamesOf("press.step").empty());

    // Changes of the renamed file are seen.
    Box(10, 10, 10, {50, 0, 0});
    ASSERT_TRUE(SaveDocument(session.ExportState(), folder / "pin.SPARK"));
    fs::last_write_time(folder / "pin.SPARK", fs::file_time_type::clock::now() + std::chrono::seconds(5));
    ComponentLibrary fresh;
    EXPECT_EQ(fresh.Load(ComponentFileName(old))->bodies.size(), 2u);
    EXPECT_EQ(library.Load(ComponentFileName(old))->bodies.size(), 2u);
}

TEST(NumberedNames, TheEndingComesLastAgain) {
    EXPECT_EQ(WithEndingLast("Part1.SPARK (1)"), "Part1 (1).SPARK");
    EXPECT_EQ(WithEndingLast("a.b.stl (12)"), "a.b (12).stl");
    EXPECT_EQ(OwnFileOf(WithEndingLast("Gear.SPARKS (2)")), OwnFile::Assembly);
    for (const char* name : {"Part1.SPARK", "Part1 (1).SPARK", "Part1 (1)", "Part1.SPARK (new)", "Part1.SPARK ()", "Plate 2.5 (1)",
                             "Dr. Miller (1)", ".SPARK (1)", "a.b/Part (1)", " (1)", ")", ""}) {
        EXPECT_EQ(WithEndingLast(name), name);
    }
}
