// The kinds of standard parts beyond fasteners, and what all parts of the library are made of.
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/materials/material_library.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace {

using namespace spark3d::generators;
using spark3d::kernel::KernelAdapter;

std::vector<std::string> NewIds() {
    std::vector<std::string> ids;
    for (const auto& family : LibraryFamilies()) {
        if (family.group > LibraryGroup::Steel) {
            ids.push_back(family.id);
        }
    }
    return ids;
}

spark3d::kernel::BoundingBox BoxOf(const LibraryItem& item) {
    const auto part = MakeLibraryPart(item);
    EXPECT_TRUE(part) << LibraryPartName(item) << ": " << part.error;
    return part ? KernelAdapter::ComputeBoundingBox(part.value).value : spark3d::kernel::BoundingBox{};
}

class ContentCenterFamilyTest : public ::testing::TestWithParam<std::string> {};

TEST_P(ContentCenterFamilyTest, TheFirstMiddleAndLastSizeAreGoodSolids) {
    const auto& family = *FindLibraryFamily(GetParam());
    ASSERT_FALSE(family.sizes.empty());
    for (const std::size_t at : {std::size_t{0}, family.sizes.size() / 2, family.sizes.size() - 1}) {
        const auto& size = family.sizes[at];
        const LibraryItem item{family.id, size.name, size.lengths.empty() ? 0.0 : size.lengths.front()};
        const auto part = MakeLibraryPart(item);
        ASSERT_TRUE(part) << LibraryPartName(item) << ": " << part.error;
        EXPECT_TRUE(KernelAdapter::Validate(part.value).isValid) << LibraryPartName(item);
        const auto volume = KernelAdapter::ComputeVolume(part.value);
        const auto box = KernelAdapter::ComputeBoundingBox(part.value);
        ASSERT_TRUE(volume && box) << LibraryPartName(item);
        EXPECT_GT(volume.value, 0.0) << LibraryPartName(item);
        EXPECT_LE(volume.value, 1.001 * box.value.SizeX() * box.value.SizeY() * box.value.SizeZ()) << LibraryPartName(item);
    }
}

INSTANTIATE_TEST_SUITE_P(All, ContentCenterFamilyTest, ::testing::ValuesIn(NewIds()), [](const auto& info) {
    std::string name = info.param;
    std::replace_if(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) == 0; }, '_');
    return name;
});

TEST(ContentCenterTest, EveryPartHasMaterialsWithProperties) {
    for (const auto& family : LibraryFamilies()) {
        ASSERT_FALSE(family.materials.empty()) << family.id;
        for (const auto& id : family.materials) {
            const auto* material = spark3d::materials::Find(id);
            ASSERT_NE(material, nullptr) << family.id << ": " << id;
            EXPECT_EQ(material->id, id) << family.id;
            EXPECT_GT(material->density, 0.0) << id;
            EXPECT_EQ(std::count(family.materials.begin(), family.materials.end(), id), 1) << family.id << ": " << id;
        }
        const auto* usual = spark3d::materials::Find(family.materials.front());
        EXPECT_TRUE(usual->youngsModulus || usual->tensileStrength) << usual->id << " says nothing about its strength";
    }
}

TEST(ContentCenterTest, AKeySaysTheMaterialOnlyWhenItIsNotTheUsualOne) {
    LibraryItem item{"iso-4017", "M8", 30.0};
    EXPECT_EQ(MaterialOfPart(item), "bolt-steel-class-8-8");
    item.material = "bolt-steel-class-8-8";
    EXPECT_EQ(LibraryKey(item), "library:iso-4017?size=M8&length=30");
    item.material = "bolt-stainless-a2-70";
    item.modeledThread = true;
    const auto key = LibraryKey(item);
    EXPECT_EQ(key, "library:iso-4017?size=M8&length=30&material=bolt-stainless-a2-70&thread=modeled");
    const auto read = ReadLibraryKey(key);
    ASSERT_TRUE(read);
    EXPECT_EQ(read->material, "bolt-stainless-a2-70");
    EXPECT_EQ(read->length, 30.0);
    EXPECT_TRUE(read->modeledThread);
}

TEST(ContentCenterTest, APlacedPartWeighsWhatItsMaterialWeighs) {
    spark3d::document::ComponentLibrary parts;
    const auto materialOf = [&](const char* key) { return parts.Load(key)->properties.at("material"); };
    const auto nameOf = [](const char* id) { return spark3d::materials::Find(id)->name; };
    EXPECT_EQ(materialOf("library:iso-4017?size=M8&length=30"), nameOf("bolt-steel-class-8-8"));
    EXPECT_EQ(materialOf("library:iso-4017?size=M8&length=30&material=titanium-ti-6al-4v"), nameOf("titanium-ti-6al-4v"));
    EXPECT_EQ(materialOf("library:iso-4017?size=M8&length=30&material=from-a-newer-version"), "Steel, Mild");
}

TEST(ContentCenterTest, SizesAreThoseOfTheStandards) {
    const auto ring = BoxOf({"o-ring-as568", "-012", 0.0});
    EXPECT_NEAR(ring.SizeX(), (0.364 + 2 * 0.070) * 25.4, 0.02);
    EXPECT_NEAR(ring.SizeZ(), 0.070 * 25.4, 0.02);
    const auto stud = BoxOf({"lumber-dimension", "2 x 4", 8.0});
    EXPECT_NEAR(std::min(stud.SizeX(), stud.SizeY()), 1.5 * 25.4, 0.01);
    EXPECT_NEAR(std::max(stud.SizeX(), stud.SizeY()), 3.5 * 25.4, 0.01);
}

} // namespace
