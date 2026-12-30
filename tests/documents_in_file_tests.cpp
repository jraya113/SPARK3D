// Several documents in one SPARK3D file: their addresses, and changing one without the others.
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/writer.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::package;

std::vector<Entry> Part(const std::string& text) {
    return {{"document.json", "{\"text\":\"" + text + "\"}", 3}, {"shapes/1.brep", "shape of " + text}};
}

class DocumentsInFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_documents_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        file = folder / "Pump.SPARK";
        shaft = file / "parts" / "Shaft.SPARK";
        sheet = file / "drawings" / "Shaft.SPARK";
    }
    void TearDown() override { fs::remove_all(folder); }

    /// An assembly with a part and a drawing
    void MakePump() const {
        ASSERT_EQ(SaveAt(file, Kind::Assembly, Part("pump")), "");
        ASSERT_EQ(SaveAt(shaft, Kind::Part, Part("shaft")), "");
        ASSERT_EQ(SaveAt(sheet, Kind::Drawing, {{"drawing.json", "{}"}}), "");
    }

    static std::string Bytes(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    static std::string Shape(const fs::path& address) {
        const auto reader = OpenAt(address);
        return reader ? reader->Read("shapes/1.brep").value_or("no shape") : "no document";
    }

    fs::path folder;
    fs::path file;
    fs::path shaft;
    fs::path sheet;
};

} // namespace

TEST_F(DocumentsInFileTest, AnAddressSaysWhereADocumentIs) {
    EXPECT_EQ(PlaceOf(file), (Place{file, ""}));
    EXPECT_EQ(PlaceOf(shaft), (Place{file, "parts/Shaft"}));
    EXPECT_EQ(AddressOf(PlaceOf(shaft)), shaft);
    EXPECT_EQ(FileOf(shaft), file);
    EXPECT_EQ(HomeOf(shaft), folder);
    EXPECT_EQ(HomeOf(file), folder);
    // Ordinary folders stay ordinary.
    EXPECT_TRUE(PlaceOf(folder / "parts" / "Shaft.SPARK").IsMain());
    EXPECT_TRUE(PlaceOf(file / "other" / "Shaft.SPARK").IsMain());
    EXPECT_TRUE(PlaceOf(file / "parts" / "Shaft.step").IsMain());
    fs::create_directories(folder / "Old.SPARK" / "parts");
    EXPECT_TRUE(PlaceOf(folder / "Old.SPARK" / "parts" / "Shaft.SPARK").IsMain()) << "This is a folder on the disk";
}

TEST_F(DocumentsInFileTest, SavingOneDocumentLeavesTheOthers) {
    MakePump();
    ASSERT_EQ(SaveAt(shaft, Kind::Part, Part("longer shaft")), "");
    EXPECT_EQ(Shape(shaft), "shape of longer shaft");
    EXPECT_EQ(Shape(file), "shape of pump");
    ASSERT_EQ(SaveAt(file, Kind::Assembly, Part("new pump")), "");
    EXPECT_EQ(Shape(shaft), "shape of longer shaft");
    EXPECT_EQ(Shape(file), "shape of new pump");

    const auto documents = DocumentsIn(file);
    ASSERT_EQ(documents.size(), 3U);
    EXPECT_EQ(documents[0].inside, "");
    EXPECT_EQ(documents[0].kind, Kind::Assembly);
    EXPECT_EQ(documents[1].inside, "drawings/Shaft");
    EXPECT_EQ(documents[1].kind, Kind::Drawing);
    EXPECT_EQ(documents[2].name, "Shaft");
    EXPECT_EQ(documents[2].kind, Kind::Part);
}

TEST_F(DocumentsInFileTest, TheOrderOfTheSavesDoesNotChangeTheBytes) {
    MakePump();
    const std::string first = Bytes(file);
    ASSERT_EQ(SaveAt(sheet, Kind::Drawing, {{"drawing.json", "{}"}}), "");
    ASSERT_EQ(SaveAt(file, Kind::Assembly, Part("pump")), "");
    EXPECT_EQ(Bytes(file), first);
}

TEST_F(DocumentsInFileTest, AStampFollowsItsOwnDocument) {
    MakePump();
    const auto shaftBefore = StampOf(shaft);
    const auto pumpBefore = StampOf(file);
    ASSERT_TRUE(shaftBefore && pumpBefore);
    ASSERT_EQ(SaveAt(shaft, Kind::Part, Part("a much longer shaft")), "");
    EXPECT_NE(StampOf(shaft), shaftBefore);
    EXPECT_EQ(StampOf(file), pumpBefore);
    // Saved later with the same content
    ASSERT_EQ(SaveAt(shaft, Kind::Part, Part("shaft")), "");
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::hours(1));
    EXPECT_EQ(StampOf(shaft), shaftBefore);
    EXPECT_FALSE(StampOf(file / "parts" / "Gear.SPARK"));
    EXPECT_TRUE(IsThere(shaft));
    EXPECT_FALSE(IsThere(file / "parts" / "Gear.SPARK"));
    fs::remove(file);
    EXPECT_FALSE(IsThere(shaft));
}

TEST_F(DocumentsInFileTest, ADocumentCannotGoIntoAFileThatIsNotThereOrDamaged) {
    EXPECT_NE(SaveAt(shaft, Kind::Part, Part("shaft")), "");
    EXPECT_FALSE(fs::exists(file));
    std::ofstream(file) << "PK but nothing else";
    EXPECT_NE(SaveAt(shaft, Kind::Part, Part("shaft")), "");
    std::string problem;
    EXPECT_FALSE(OpenAt(shaft, &problem));
    EXPECT_FALSE(problem.empty());
}

TEST_F(DocumentsInFileTest, SavingRefusesWhenOtherDocumentsWouldBeLost) {
    MakePump();
    std::string damaged = Bytes(file);
    const std::string name = "drawings/Shaft/drawing.json";
    std::size_t at = damaged.find(name); // First in the manifest, then behind its header
    while (at != std::string::npos && damaged.compare(at - 30, 4, "PK\3\4") != 0) {
        at = damaged.find(name, at + 1);
    }
    ASSERT_NE(at, std::string::npos);
    damaged[at - 30] = 'X';
    const std::string cut = damaged.substr(0, damaged.size() / 2);
    for (const auto& bytes : {damaged, cut}) {
        std::ofstream(file, std::ios::binary) << bytes;
        EXPECT_NE(SaveAt(file, Kind::Assembly, Part("changed")).find("stays as it was"), std::string::npos);
        EXPECT_NE(SaveAt(shaft, Kind::Part, Part("changed")), "");
        EXPECT_EQ(Bytes(file), bytes);
    }
    // Only a file of another kind can be replaced.
    std::ofstream(file, std::ios::binary) << "{}";
    EXPECT_EQ(SaveAt(file, Kind::Assembly, Part("pump")), "");
    EXPECT_EQ(DocumentsIn(file).size(), 1U);
}

TEST_F(DocumentsInFileTest, AFalseSizeIsDamage) {
    auto released = PackListed({"released.json", R"({"revision":"A","content":"x"})", 1});
    const auto main = PackListed(Part("pump").front());
    ASSERT_TRUE(released && main);
    for (const int method : {0, 8}) {
        released->method = method;
        released->size = std::uint64_t{1} << 40;
        const auto bytes = WriteContainer(Kind::Part, std::vector{*main, *released});
        ASSERT_TRUE(bytes);
        std::ofstream(file, std::ios::binary) << *bytes;
        std::string problem;
        const auto container = Container::Load(file, problem);
        ASSERT_TRUE(container) << problem;
        EXPECT_FALSE(container->Read({}, "released.json"));
        EXPECT_TRUE(container->Read({}, "document.json"));
        EXPECT_EQ(SaveAt(file, Kind::Part, Part("pump")), "");
    }
}

TEST_F(DocumentsInFileTest, TextThatIsTooDeepIsDamageForBothReaders) {
    MakePump();
    const std::string deep = "{\"features\":" + std::string(200'000, '[') + std::string(200'000, ']') + "}";
    std::string problem;
    auto container = Container::Load(file, problem);
    ASSERT_TRUE(container) << problem;
    ASSERT_TRUE(container->Put("parts/Shaft", Kind::Part, {{"document.json", deep, 3}}));
    EXPECT_FALSE(container->Read("parts/Shaft", "document.json"));
    ASSERT_EQ(container->Save(file), "");
    const auto reader = OpenAt(shaft);
    ASSERT_TRUE(reader);
    EXPECT_FALSE(reader->Read("document.json"));
    // It goes along unchanged when another document is saved.
    EXPECT_EQ(SaveAt(file, Kind::Assembly, Part("changed")), "");
    EXPECT_EQ(DocumentsIn(file).size(), 3U);
}

TEST_F(DocumentsInFileTest, NewDocumentsGetFreeNames) {
    MakePump();
    std::string problem;
    auto container = Container::Load(file, problem);
    ASSERT_TRUE(container) << problem;
    EXPECT_EQ(container->FreePlace(Kind::Part, "Gear"), "parts/Gear");
    EXPECT_EQ(container->FreePlace(Kind::Part, "SHAFT"), "parts/SHAFT 2") << "Windows and people take it for the same name";
    EXPECT_EQ(container->FreePlace(Kind::Assembly, "a/b:c."), "parts/a_b_c");
    EXPECT_EQ(container->FreePlace(Kind::Presentation, " "), "presentations/Unnamed");
    EXPECT_EQ(FitName(std::string(119, 'a') + "\xC3\xA4"), std::string(119, 'a'));
}

TEST_F(DocumentsInFileTest, DocumentsMoveBetweenFiles) {
    MakePump();
    std::string problem;
    auto pump = Container::Load(file, problem);
    ASSERT_TRUE(pump);
    Container alone;
    ASSERT_TRUE(alone.Copy(*pump, "parts/Shaft", ""));
    EXPECT_FALSE(alone.Copy(*pump, "parts/Gear", "parts/Gear"));
    ASSERT_EQ(alone.Save(folder / "Shaft.SPARK"), "");
    EXPECT_EQ(Shape(folder / "Shaft.SPARK"), "shape of shaft");
    // The same as if it had been saved there
    ASSERT_EQ(SaveAt(folder / "Saved.SPARK", Kind::Part, Part("shaft")), "");
    EXPECT_EQ(Bytes(folder / "Shaft.SPARK"), Bytes(folder / "Saved.SPARK"));

    pump->Remove("parts/Shaft");
    ASSERT_EQ(pump->Save(file), "");
    EXPECT_FALSE(IsThere(shaft));
    EXPECT_TRUE(IsThere(sheet));
    pump->Remove("");
    EXPECT_NE(pump->Save(file), "") << "A file needs its main document";
}

TEST_F(DocumentsInFileTest, TheFirstSaveKeepsABackup) {
    MakePump();
    fs::path backup = file;
    backup += ".bak";
    ASSERT_TRUE(fs::exists(backup)) << "The file got its second document";
    const auto kept = Bytes(backup);
    ASSERT_EQ(SaveAt(file, Kind::Assembly, Part("changed")), "");
    EXPECT_EQ(Bytes(backup), kept);
    ASSERT_EQ(SaveAt(folder / "One.SPARK", Kind::Part, Part("a")), "");
    ASSERT_EQ(SaveAt(folder / "One.SPARK", Kind::Part, Part("b")), "");
    EXPECT_FALSE(fs::exists(folder / "One.SPARK.bak"));
}

TEST_F(DocumentsInFileTest, KindsComeFromTheContentWithoutAManifest) {
    const std::string assembly = R"({"features":[{"type":"Component"}],"properties":{}})";
    const auto bytes = Write(std::vector<Entry>{{"document.json", assembly},
                                                {"parts/A/document.json", R"({"features":[],"properties":{}})"},
                                                {"parts/B/document.json", R"({"features":[],"properties":{"assembly":"1"}})"},
                                                {"parts/C/document.json", "damaged"},
                                                {"presentations/P/presentation.json", "{}"},
                                                {"parts/notes.txt", "of another program"}});
    std::ofstream(file, std::ios::binary) << bytes.value();
    const auto documents = DocumentsIn(file);
    ASSERT_EQ(documents.size(), 5U);
    EXPECT_EQ(documents[0].kind, Kind::Assembly);
    EXPECT_EQ(documents[1].kind, Kind::Part);
    EXPECT_EQ(documents[2].kind, Kind::Assembly);
    EXPECT_EQ(documents[3].kind, Kind::Part);
    EXPECT_EQ(documents[4].kind, Kind::Presentation);
}
