// Copies of documents between files, with everything they use.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/linked_parts.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/package/revisions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::document;
using spark3d::package::Kind;

class FileContentsTest : public spark3d::tests::SketchModelTest {
protected:
    void SetUp() override {
        SketchModelTest::SetUp();
        folder = fs::temp_directory_path() / (std::string("spark3d_contents_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder / "parts");
    }
    void TearDown() override { fs::remove_all(folder); }

    [[nodiscard]] std::string At(const std::string& name) const { return ComponentFileName(folder / name); }

    std::string Part(const std::string& name, double width) {
        session.Reset();
        Box(width, 10, 10);
        const auto saved = SaveDocument(session.ExportState(), folder / name);
        EXPECT_TRUE(saved) << saved.error;
        return At(name);
    }

    std::string Assembly(const std::string& name, const std::vector<std::string>& files) {
        ComponentLibrary library;
        std::vector<std::shared_ptr<const ComponentPart>> parts;
        for (const auto& file : files) {
            parts.push_back(library.Load(file));
            EXPECT_TRUE(IsUsable(*parts.back())) << parts.back()->error;
        }
        const auto state = AssembleInPlace(parts, LengthUnit::Millimeter);
        EXPECT_TRUE(state) << state.error;
        const auto saved = SaveDocument(state.value, folder / name);
        EXPECT_TRUE(saved) << saved.error;
        return At(name);
    }

    /// Of all bodies, after everything was built again. Negative when a part is missing.
    static double Volume(const std::string& file) {
        const auto state = LoadDocument(ComponentPath(file));
        if (!state) {
            return -1.0;
        }
        DocumentSession opened;
        if (!opened.LoadState(state.value).ok) {
            return -2.0;
        }
        double sum = 0.0;
        for (const auto& f : opened.ListFeatures()) {
            if (f.component && !IsUsable(*f.component)) {
                return -3.0;
            }
        }
        for (const auto& body : opened.ListBodies()) {
            sum += body.volume;
        }
        return sum;
    }

    static std::vector<std::string> Insides(const std::string& file) {
        std::vector<std::string> out;
        const auto contents = ListContents(file);
        EXPECT_TRUE(contents) << contents.error;
        for (const auto& each : contents.value) {
            out.push_back(each.inside);
        }
        return out;
    }

    static bool TakeAll(const std::string&) { return true; }

    fs::path folder;
};

using Names = std::vector<std::string>;

TEST_F(FileContentsTest, LinkedFilesAreTakenIntoTheFile) {
    const auto pin = Part("parts/pin.SPARK", 10);
    const auto plate = Part("parts/plate.SPARK", 20);
    const auto press = Assembly("press.SPARK", {pin, plate});
    const auto some = PackLinks(press, [&](const std::string& file) { return file == pin; });
    ASSERT_TRUE(some) << some.error;
    EXPECT_EQ(Insides(press), (Names{"", "parts/pin"}));
    fs::remove(folder / "parts" / "pin.SPARK");
    EXPECT_NEAR(Volume(press), 3000.0, 1e-6) << "the plate is still linked";
    const auto all = PackLinks(press);
    ASSERT_TRUE(all) << all.error;
    fs::remove_all(folder / "parts");
    EXPECT_NEAR(Volume(press), 3000.0, 1e-6);
    const auto none = PackLinks(press);
    ASSERT_TRUE(none);
    EXPECT_TRUE(none.value.places.empty());
}

TEST_F(FileContentsTest, APartMovesIntoAFileThatOthersCanUse) {
    const auto press = Assembly("press.SPARK", {Part("parts/pin.SPARK", 10)});
    ASSERT_TRUE(PackLinks(press));
    fs::remove_all(folder / "parts");
    const auto moved = MoveOut(press + "/parts/pin.SPARK", At("shared.SPARK"));
    ASSERT_TRUE(moved) << moved.error;
    EXPECT_EQ(Insides(press), Names{""});
    const auto contents = ListContents(press);
    ASSERT_TRUE(contents);
    EXPECT_EQ(contents.value.front().links, Names{At("shared.SPARK")});
    EXPECT_NEAR(Volume(press), 1000.0, 1e-6);
    EXPECT_FALSE(MoveOut(press, At("all.SPARK")));
}

TEST_F(FileContentsTest, AMissingFileStaysLinked) {
    const auto pin = Part("parts/pin.SPARK", 10);
    const auto press = Assembly("press.SPARK", {pin});
    fs::remove(folder / "parts" / "pin.SPARK");
    const auto packed = PackLinks(press);
    ASSERT_TRUE(packed) << packed.error;
    EXPECT_EQ(packed.value.missing, Names{pin});
    const auto contents = ListContents(press);
    ASSERT_TRUE(contents);
    EXPECT_EQ(contents.value.front().links, Names{pin});
}

TEST_F(FileContentsTest, OnlyTheMainDocumentStays) {
    const auto press = Assembly("press.SPARK", {Part("parts/pin.SPARK", 10)});
    ASSERT_TRUE(PackLinks(press));
    const auto kept = KeepOnlyMain(press);
    ASSERT_TRUE(kept) << kept.error;
    EXPECT_EQ(Insides(press), Names{""});
}

TEST_F(FileContentsTest, APartGoesBesideADocumentFromBeforeThereWerePackages) {
    session.Reset();
    Box(10, 10, 10);
    const auto old = SerializeDocument(session.ExportState());
    ASSERT_TRUE(old) << old.error;
    std::ofstream(folder / "old.spark3d", std::ios::binary) << old.value;
    session.Reset();
    Box(20, 10, 10);
    const auto saved = SaveDocument(session.ExportState(), folder / "old.spark3d" / "parts" / "new.SPARK");
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_NEAR(Volume(At("old.spark3d")), 1000.0, 1e-6);
    EXPECT_NEAR(Volume(At("old.spark3d/parts/new.SPARK")), 2000.0, 1e-6);
}

} // namespace

TEST_F(FileContentsTest, PacksAnAssemblyWithAllItsParts) {
    const auto pin = Part("parts/pin.SPARK", 10);
    const auto plate = Part("parts/plate.SPARK", 20);
    const auto group = Assembly("group.SPARK", {pin, plate});
    const auto press = Assembly("press.SPARK", {group, pin});
    const auto packed = CopyOut(press, At("one.SPARK"), TakeAll);
    ASSERT_TRUE(packed) << packed.error;
    EXPECT_TRUE(packed.value.missing.empty());
    EXPECT_EQ(Insides(At("one.SPARK")), (Names{"", "parts/group", "parts/pin", "parts/plate"})) << "the pin is there once";
    // Nothing else is needed, and the file can have any name.
    fs::remove_all(folder / "parts");
    fs::remove(folder / "group.SPARK");
    fs::remove(folder / "press.SPARK");
    fs::create_directories(folder / "elsewhere");
    fs::rename(folder / "one.SPARK", folder / "elsewhere" / "other.SPARK");
    EXPECT_NEAR(Volume(At("elsewhere/other.SPARK")), 4000.0, 1e-6);
    EXPECT_NEAR(Volume(At("elsewhere/other.SPARK/parts/group.SPARK")), 3000.0, 1e-6);

    const auto contents = ListContents(At("elsewhere/other.SPARK"));
    ASSERT_TRUE(contents);
    EXPECT_EQ(contents.value[0].kind, Kind::Assembly);
    EXPECT_EQ(contents.value[0].name, "other");
    EXPECT_EQ(contents.value[2].usedBy.size(), 2u);
    EXPECT_TRUE(contents.value[2].links.empty());
}

TEST_F(FileContentsTest, ACopyKeepsLinksToOtherFiles) {
    const auto pin = Part("parts/pin.SPARK", 10);
    const auto press = Assembly("press.SPARK", {pin});
    const auto part = Part("plate.SPARK", 20);
    ASSERT_TRUE(CopyInto(press, {part}));
    fs::create_directories(folder / "deep" / "er");
    ASSERT_TRUE(CopyFile(press, At("deep/er/copy.SPARK")));
    EXPECT_EQ(Insides(At("deep/er/copy.SPARK")), (Names{"", "parts/plate"}));
    EXPECT_NEAR(Volume(At("deep/er/copy.SPARK")), 1000.0, 1e-6);
    const auto contents = ListContents(At("deep/er/copy.SPARK"));
    ASSERT_TRUE(contents);
    EXPECT_EQ(contents.value[0].links, Names{pin});
}

TEST_F(FileContentsTest, TheSamePartIsCopiedOnlyOnce) {
    const auto press = Part("press.SPARK", 5);
    const auto pin = Part("parts/pin.SPARK", 10);
    const auto first = CopyInto(press, {pin});
    ASSERT_TRUE(first) << first.error;
    EXPECT_EQ(first.value.places.at(pin), At("press.SPARK/parts/pin.SPARK"));
    const auto again = CopyInto(press, {pin});
    ASSERT_TRUE(again);
    EXPECT_EQ(again.value.places.at(pin), first.value.places.at(pin));
    EXPECT_EQ(Insides(press), (Names{"", "parts/pin"}));
    Part("parts/pin.SPARK", 12);
    const auto other = CopyInto(press, {pin});
    ASSERT_TRUE(other);
    EXPECT_EQ(other.value.places.at(pin), At("press.SPARK/parts/pin 2.SPARK")) << "another part with the same name";
    EXPECT_NEAR(Volume(first.value.places.at(pin)), 1000.0, 1e-6);
    EXPECT_NEAR(Volume(other.value.places.at(pin)), 1200.0, 1e-6);
}

TEST_F(FileContentsTest, DrawingsAndPresentationsFindTheirModelInTheFile) {
    const auto pin = Part("pin.SPARK", 10);
    ASSERT_TRUE(SaveSheetFile({{{0, pin}}, {}, {}}, folder / "sheet.SPARK"));
    PresentationFile show;
    show.model = pin;
    show.views.Add({});
    ASSERT_TRUE(SavePresentation(show, folder / "show.SPARK"));
    // Both name the file that they go into.
    ASSERT_TRUE(CopyInto(pin, {At("sheet.SPARK"), At("show.SPARK")}));
    EXPECT_EQ(Insides(pin), (Names{"", "drawings/sheet", "presentations/show"}));
    fs::rename(folder / "pin.SPARK", folder / "bolt.SPARK");
    const auto sheet = LoadSheetFile(folder / "bolt.SPARK/drawings/sheet.SPARK");
    ASSERT_TRUE(sheet) << sheet.error;
    EXPECT_EQ(sheet.value.models.at(0), At("bolt.SPARK"));
    const auto shown = LoadPresentation(folder / "bolt.SPARK/presentations/show.SPARK");
    ASSERT_TRUE(shown) << shown.error;
    EXPECT_EQ(shown.value.model, At("bolt.SPARK"));
}

TEST_F(FileContentsTest, ARenamedPartIsStillFound) {
    const auto press = Assembly("press.SPARK", {Part("pin.SPARK", 10), Part("plate.SPARK", 20)});
    const auto file = At("one.SPARK");
    ASSERT_TRUE(CopyOut(press, file, TakeAll));
    const auto bolt = RenameInFile(At("one.SPARK/parts/pin.SPARK"), "bolt");
    ASSERT_TRUE(bolt) << bolt.error;
    EXPECT_EQ(bolt.value, At("one.SPARK/parts/bolt.SPARK"));
    EXPECT_EQ(Insides(file), (Names{"", "parts/bolt", "parts/plate"}));
    EXPECT_NEAR(Volume(file), 3000.0, 1e-6);
    const auto names = [&]() {
        Names out;
        for (const auto& f : LoadDocument(ComponentPath(file)).value.features) {
            out.push_back(f.name);
        }
        return out;
    };
    EXPECT_EQ(names(), (Names{"bolt:1", "plate:1"}));
    EXPECT_FALSE(RenameInFile(bolt.value, "Plate"));
    EXPECT_TRUE(RenameInFile(bolt.value, "Bolt")) << "only a capital letter";
    EXPECT_FALSE(RenameInFile(file, "x")) << "the main document has the name of the file";
}

TEST_F(FileContentsTest, ANameThatTheUserGaveStaysWhenItsPartIsRenamed) {
    const auto file = Assembly("one.SPARK", {Part("pin.SPARK", 10)});
    ASSERT_TRUE(PackLinks(file));
    auto state = LoadDocument(ComponentPath(file));
    ASSERT_TRUE(state) << state.error;
    state.value.features.at(0).name = "pin of the door";
    ASSERT_TRUE(SaveDocument(state.value, file));
    ASSERT_TRUE(RenameInFile(At("one.SPARK/parts/pin.SPARK"), "bolt"));
    EXPECT_EQ(LoadDocument(ComponentPath(file)).value.features.at(0).name, "pin of the door");
}

TEST_F(FileContentsTest, AnotherNameForAPartRaisesNoRevision) {
    const auto file = Assembly("one.SPARK", {Part("pin.SPARK", 10)});
    ASSERT_TRUE(PackLinks(file));
    ASSERT_TRUE(spark3d::package::Release(file).empty());
    ASSERT_TRUE(RenameInFile(At("one.SPARK/parts/pin.SPARK"), "bolt"));
    for (const auto& [inside, revision] : spark3d::package::RevisionsIn(file)) {
        EXPECT_FALSE(revision.isChanged) << inside;
        EXPECT_EQ(revision.now, "A") << inside;
    }
}

TEST_F(FileContentsTest, OnlyWhatNobodyUsesCanBeRemoved) {
    const auto press = Assembly("press.SPARK", {Part("pin.SPARK", 10)});
    const auto file = At("one.SPARK");
    ASSERT_TRUE(CopyOut(press, file, TakeAll));
    ASSERT_TRUE(CopyInto(file, {Part("spare.SPARK", 30)}));
    const auto refused = RemoveFromFile(At("one.SPARK/parts/pin.SPARK"));
    EXPECT_FALSE(refused);
    EXPECT_NE(refused.error.find("used by one"), std::string::npos) << refused.error;
    EXPECT_TRUE(RemoveFromFile(At("one.SPARK/parts/spare.SPARK")));
    EXPECT_EQ(Insides(file), (Names{"", "parts/pin"}));
}

TEST_F(FileContentsTest, APartGetsAFileOfItsOwn) {
    const auto group = Assembly("group.SPARK", {Part("pin.SPARK", 10)});
    const auto press = Assembly("press.SPARK", {group});
    ASSERT_TRUE(CopyOut(press, At("one.SPARK"), TakeAll));
    ASSERT_TRUE(CopyOut(At("one.SPARK/parts/group.SPARK"), At("alone.SPARK")));
    EXPECT_EQ(Insides(At("alone.SPARK")), (Names{"", "parts/pin"})) << "what it uses from its file goes along";
    fs::remove(folder / "one.SPARK");
    EXPECT_NEAR(Volume(At("alone.SPARK")), 1000.0, 1e-6);
}

TEST_F(FileContentsTest, AMissingPartIsNamed) {
    const auto pin = Part("pin.SPARK", 10);
    const auto press = Assembly("press.SPARK", {pin, Part("plate.SPARK", 20)});
    fs::remove(folder / "pin.SPARK");
    const auto packed = CopyOut(press, At("one.SPARK"), TakeAll);
    ASSERT_TRUE(packed) << packed.error;
    EXPECT_EQ(packed.value.missing, Names{pin});
    EXPECT_EQ(ListContents(At("one.SPARK")).value.at(0).links, Names{pin}) << "it can come back";
    EXPECT_FALSE(CopyInto(press, {At("nothing.SPARK")}));
}
