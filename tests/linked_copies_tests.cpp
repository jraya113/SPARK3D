// Assemblies that keep a copy of the parts that they link from other files.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/file_contents.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/file_links.hpp"
#include "spark3d/package/revisions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::document;
namespace package = spark3d::package;

class LinkedCopiesTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_copies_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        SaveBox("bolt", 5);
        SaveAssembly("pump", {"bolt"});
    }
    void TearDown() override { fs::remove_all(folder); }

    [[nodiscard]] fs::path At(const std::string& name) const { return folder / (name + ".SPARK"); }

    /// A block of 10 x 10 and this height
    void SaveBox(const std::string& name, double height) const {
        DocumentSession session;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", height}};
        ASSERT_TRUE(session.AddFeature(box).ok);
        ASSERT_TRUE(SaveDocument(session.ExportState(), At(name)));
    }

    void SaveAssembly(const std::string& name, const std::vector<std::string>& parts, LinkedCopies copies = LinkedCopies::Keep) const {
        DocumentSession session;
        ComponentLibrary library;
        for (const auto& part : parts) {
            FeatureNode f;
            f.type = FeatureType::Component;
            f.componentFile = ComponentFileName(At(part));
            f.component = library.Load(f);
            ASSERT_TRUE(session.AddFeature(f).ok);
        }
        ASSERT_TRUE(SaveDocument(session.ExportState(), At(name), copies));
    }

    /// A saved assembly as a user opens it
    struct Opened {
        ComponentLibrary library;
        DocumentSession session;

        explicit Opened(const fs::path& file) {
            const auto state = LoadDocument(file, &library);
            EXPECT_TRUE(state) << state.error;
            EXPECT_TRUE(session.LoadState(state.value).ok);
        }
        [[nodiscard]] double Volume() const {
            double sum = 0.0;
            for (const auto& body : session.ListBodies()) {
                sum += body.volume;
            }
            return sum;
        }
        [[nodiscard]] const ComponentPart& Part() const {
            part = session.ListFeatures().at(0).component;
            return *part;
        }
        mutable std::shared_ptr<const ComponentPart> part;
    };

    [[nodiscard]] std::size_t Copies(const std::string& name) const {
        const auto names = package::Reader::OpenFile(At(name))->Names();
        return static_cast<std::size_t>(std::count_if(names.begin(), names.end(), [](const auto& each) { return each.starts_with("linked/"); }));
    }

    [[nodiscard]] std::string BytesOf(const std::string& name) const {
        std::ifstream in(At(name), std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    fs::path folder;
};

} // namespace

TEST_F(LinkedCopiesTest, AnAssemblyAloneHasAllItsParts) {
    const fs::path elsewhere = folder / "sent" / "pump.SPARK";
    fs::create_directories(elsewhere.parent_path());
    fs::copy_file(At("pump"), elsewhere);
    Opened pump(elsewhere);
    EXPECT_NEAR(pump.Volume(), 500.0, 1e-6);
    EXPECT_FALSE(pump.Part().copy.empty());
    EXPECT_EQ(pump.Part().name, "bolt");
    EXPECT_EQ(pump.Part().faceIds.size(), 6U) << "constraints find their faces";
    EXPECT_FALSE(pump.library.HasChanged(pump.Part())) << "there is nothing newer to take over";

    ASSERT_TRUE(pump.session.ReloadComponents(pump.library).ok);
    EXPECT_NEAR(pump.Volume(), 500.0, 1e-6);
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), elsewhere));
    EXPECT_NEAR(Opened(elsewhere).Volume(), 500.0, 1e-6) << "the copy is still in the file";
}

TEST_F(LinkedCopiesTest, AChangedPartWaitsUntilItIsTakenOver) {
    SaveBox("bolt", 8);
    Opened pump(At("pump"));
    EXPECT_NEAR(pump.Volume(), 500.0, 1e-6);
    EXPECT_TRUE(pump.library.HasChanged(pump.Part()));

    ASSERT_TRUE(pump.session.ReloadComponents(pump.library).ok);
    EXPECT_NEAR(pump.Volume(), 800.0, 1e-6);
    EXPECT_TRUE(pump.Part().copy.empty());
    EXPECT_FALSE(pump.library.HasChanged(pump.Part()));
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), At("pump")));
    EXPECT_NEAR(Opened(At("pump")).Volume(), 800.0, 1e-6);
    EXPECT_EQ(Copies("pump"), 1U) << "the old copy is gone";
}

TEST_F(LinkedCopiesTest, AMovedPartIsFoundInItsNewFolder) {
    SaveBox("bolt", 8); // So the assembly shows its copy.
    Opened pump(At("pump"));
    ASSERT_FALSE(pump.Part().copy.empty());
    ASSERT_TRUE(pump.library.HasChanged(pump.Part()));

    const fs::path moved = folder / "small parts" / "bolt.SPARK";
    fs::create_directories(moved.parent_path());
    fs::rename(At("bolt"), moved);
    ASSERT_EQ(package::ChangeFileLinks(At("pump"), [&](const std::string&) { return ComponentFileName(moved); }), "");

    const auto state = LoadDocument(At("pump"), &pump.library); // The program is still open.
    ASSERT_TRUE(state) << state.error;
    ASSERT_TRUE(pump.session.LoadState(state.value).ok);
    EXPECT_EQ(pump.Part().file, ComponentFileName(moved));
    EXPECT_TRUE(pump.library.HasChanged(pump.Part())) << "the part is there, so it is not missing";
    ASSERT_TRUE(pump.session.ReloadComponents(pump.library).ok);
    EXPECT_NEAR(pump.Volume(), 800.0, 1e-6);
}

TEST_F(LinkedCopiesTest, TheRevisionGoesUpWhenThePartIsTakenOver) {
    ASSERT_EQ(package::Release(At("bolt")), "");
    ASSERT_TRUE(SaveDocument(Opened(At("pump")).session.ExportState(), At("pump"))); // The copy says "A" now.
    ASSERT_EQ(package::Release(At("pump")), "");
    SaveBox("bolt", 8);
    EXPECT_EQ(package::RevisionOfReleased(At("bolt")), "B");
    Opened pump(At("pump"));
    EXPECT_EQ(pump.Part().records.at("project"), R"({"revision":"A"})");
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), At("pump")));
    EXPECT_EQ(package::RevisionOfReleased(At("pump")), "A");

    ASSERT_TRUE(pump.session.ReloadComponents(pump.library).ok);
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), At("pump")));
    EXPECT_EQ(package::RevisionOfReleased(At("pump")), "B");
}

TEST_F(LinkedCopiesTest, ReleasingALinkedPartIsNoChange) {
    ASSERT_EQ(package::Release(At("pump")), "");
    ASSERT_EQ(package::Release(At("bolt")), "");
    Opened pump(At("pump"));
    EXPECT_FALSE(pump.library.HasChanged(pump.Part()));
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), At("pump")));
    EXPECT_EQ(package::RevisionOfReleased(At("pump")), "A");
}

TEST_F(LinkedCopiesTest, ACopyHoldsTheCopiesOfItsOwnParts) {
    SaveAssembly("station", {"pump"});
    SaveAssembly("drive", {"bolt"}, LinkedCopies::None);
    SaveAssembly("machine", {"station", "drive"});
    for (const auto* name : {"bolt", "pump", "station", "drive"}) {
        fs::remove(At(name));
    }
    Opened machine(At("machine"));
    EXPECT_NEAR(machine.Volume(), 1000.0, 1e-6);
}

TEST_F(LinkedCopiesTest, WithoutCopiesTheFileIsAlwaysRead) {
    SaveAssembly("pump", {"bolt"}, LinkedCopies::None);
    EXPECT_EQ(Copies("pump"), 0U);
    SaveBox("bolt", 8);
    Opened pump(At("pump"));
    EXPECT_NEAR(pump.Volume(), 800.0, 1e-6);
    ASSERT_TRUE(SaveDocument(pump.session.ExportState(), At("pump")));
    EXPECT_EQ(Copies("pump"), 0U) << "saving does not start with copies";
}

TEST_F(LinkedCopiesTest, AVaultUsesTheFilesAsLongAsTheyAreThere) {
    SaveBox("bolt", 8);
    SetFilesQuestion([this](const fs::path& document) { return document == At("pump"); });
    {
        Opened pump(At("pump"));
        EXPECT_NEAR(pump.Volume(), 800.0, 1e-6);
        EXPECT_TRUE(pump.Part().copy.empty());
        EXPECT_FALSE(pump.library.HasChanged(pump.Part())) << "nothing waits to be taken over";
        fs::copy_file(At("pump"), At("other"));
        EXPECT_NEAR(Opened(At("other")).Volume(), 500.0, 1e-6) << "this one is in no vault";
        fs::remove(At("bolt"));
        EXPECT_NEAR(Opened(At("pump")).Volume(), 500.0, 1e-6) << "the copy is better than nothing";
    }
    SetFilesQuestion({});
}

TEST_F(LinkedCopiesTest, FaultsAreRefusedOrLeftOut) {
    SaveBox("bolt", 8);
    fs::create_directories(folder / "set");
    fs::copy_file(At("pump"), folder / "set" / "pump.SPARK");
    for (const bool keepsFaults : {false, true}) {
        auto library = ComponentLibrary::OnlyFrom(folder / "set", keepsFaults);
        EXPECT_FALSE(library.TakesCopies());
        EXPECT_EQ(library.RefusesFaults(), !keepsFaults);
        const auto pump = library.Load(ComponentFileName(folder / "set" / "pump.SPARK"));
        EXPECT_NE(pump->error, "") << "its bolt is not in the folder, and its copy is an old one";
        EXPECT_EQ(IsUsable(*pump), keepsFaults) << pump->error;
    }
}

TEST_F(LinkedCopiesTest, SavingAgainGivesTheSameBytes) {
    const auto before = BytesOf("pump");
    ASSERT_TRUE(SaveDocument(Opened(At("pump")).session.ExportState(), At("pump")));
    EXPECT_EQ(BytesOf("pump"), before);
}

TEST_F(LinkedCopiesTest, TakingThePartsInMakesTheCopiesNeedless) {
    const auto packed = PackLinks(ComponentFileName(At("pump")));
    ASSERT_TRUE(packed) << packed.error;
    EXPECT_EQ(Copies("pump"), 0U);
    fs::remove(At("bolt"));
    EXPECT_NEAR(Opened(At("pump")).Volume(), 500.0, 1e-6);
}
