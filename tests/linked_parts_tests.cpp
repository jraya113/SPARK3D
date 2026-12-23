// The bodies of one part become parts that follow it.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_parts.hpp"

#include <gtest/gtest.h>

#include <filesystem>

namespace {

namespace fs = std::filesystem;
using namespace spark3d::document;

class LinkedPartsTest : public spark3d::tests::SketchModelTest {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_linked_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
        EXPECT_TRUE(session.SetGlobalParameter("gap", "3").ok);
        first = Box(10, 10, 10);
        second = Box(20, 10, 10, {50, 0, 0});
        source = Save(session.ExportState(), "layout");
        ASSERT_TRUE(IsUsable(*source)) << source->error;
    }
    void TearDown() override { fs::remove_all(folder); }

    std::shared_ptr<const ComponentPart> Save(const DocumentState& state, const std::string& name) {
        const auto path = folder / (name + ".spark3d");
        const auto saved = SaveDocument(state, path);
        EXPECT_TRUE(saved) << saved.error;
        return library.Load(ComponentFileName(path));
    }

    ComponentLibrary library;
    fs::path folder;
    std::string first;
    std::string second;
    std::shared_ptr<const ComponentPart> source;
};

} // namespace

TEST_F(LinkedPartsTest, PartsAndTheirAssemblyFollowTheSource) {
    std::vector<std::shared_ptr<const ComponentPart>> parts;
    for (const auto& body : {first, second}) {
        const auto made = MakeLinkedPart(source, {{body}, {}, {"gap"}}, LengthUnit::Inch);
        ASSERT_TRUE(made) << made.error;
        parts.push_back(Save(made.value, "part" + std::to_string(parts.size() + 1)));
        EXPECT_EQ(parts.back()->parameters.at("gap"), 3.0);
        EXPECT_EQ(parts.back()->bodies.size(), 1u);
    }
    const auto assembly = AssembleInPlace(parts, LengthUnit::Millimeter);
    ASSERT_TRUE(assembly) << assembly.error;
    DocumentSession whole;
    ASSERT_TRUE(whole.LoadState(assembly.value).ok);
    ASSERT_EQ(whole.ListBodies().size(), 2u);
    EXPECT_NEAR(whole.ListBodies()[1].bounds.min.x, 50.0, 1e-6) << "each part stays where it was";

    auto box = session.ListFeatures().back();
    box.parameters[param::kDz] = 40.0;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    Save(session.ExportState(), "layout");
    ASSERT_TRUE(whole.ReloadComponents(library).ok);
    EXPECT_NEAR(whole.ListBodies()[1].volume, 20.0 * 10 * 40, 1e-6) << "through both files";
    EXPECT_NEAR(whole.ListBodies()[0].volume, 1000.0, 1e-6);
}

TEST_F(LinkedPartsTest, SaysWhatIsMissing) {
    EXPECT_FALSE(MakeLinkedPart(nullptr, {{first}, {}, {}}, LengthUnit::Millimeter));
    EXPECT_FALSE(MakeLinkedPart(source, {}, LengthUnit::Millimeter));
    EXPECT_FALSE(MakeLinkedPart(source, {{"body_99"}, {}, {}}, LengthUnit::Millimeter));
    EXPECT_FALSE(MakeLinkedPart(source, {{}, {}, {"nothing"}}, LengthUnit::Millimeter));
    EXPECT_FALSE(AssembleInPlace({}, LengthUnit::Millimeter));
}
