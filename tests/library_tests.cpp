// The library of standard parts: every size of every family builds, is one valid solid and has the
// outer sizes of its table.
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <cctype>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace spark3d::generators;
using spark3d::kernel::KernelAdapter;

class LibraryFamilyTest : public ::testing::TestWithParam<std::string> {};

std::vector<std::string> FastenerIds() {
    std::vector<std::string> ids;
    for (const auto& family : LibraryFamilies()) {
        if (family.group <= LibraryGroup::Rings) { // The other groups are in content_center_tests.cpp
            ids.push_back(family.id);
        }
    }
    return ids;
}

TEST_P(LibraryFamilyTest, EverySizeIsOneSolid) {
    const auto& family = *FindLibraryFamily(GetParam());
    ASSERT_FALSE(family.sizes.empty());
    std::set<std::string> names;
    for (const auto& size : family.sizes) {
        EXPECT_TRUE(names.insert(size.name).second) << size.name << " twice";
        const bool sized = !family.sizes.front().lengths.empty();
        ASSERT_EQ(size.lengths.empty(), !sized) << size.name;
        std::vector<double> lengths{0.0};
        if (sized) {
            lengths = {size.lengths.front(), size.lengths.back()};
        }
        for (const double length : lengths) {
            const LibraryItem item{family.id, size.name, length};
            const auto part = MakeLibraryPart(item);
            ASSERT_TRUE(part) << part.error;
            const std::string name = LibraryPartName(item);
            EXPECT_EQ(spark3d::kernel::CountConnectedParts(part.value), 1) << name;
            const auto box = KernelAdapter::ComputeBoundingBox(part.value);
            ASSERT_TRUE(box) << name;
            if (sized) {
                const double mm = length * (family.inch ? 25.4 : 1.0);
                EXPECT_LE(box.value.min.z, -mm + 0.02) << name; // Nothing is shorter than its name
            } else if (family.group != LibraryGroup::Bolts && family.group != LibraryGroup::Pins) {
                EXPECT_NEAR(box.value.min.z, 0.0, 0.01) << name;
            }
            const auto volume = KernelAdapter::ComputeVolume(part.value);
            ASSERT_TRUE(volume) << name;
            EXPECT_GT(volume.value, 0.0) << name;
            EXPECT_LT(volume.value, box.value.SizeX() * box.value.SizeY() * box.value.SizeZ()) << name;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Fasteners, LibraryFamilyTest, ::testing::ValuesIn(FastenerIds()), [](const auto& test) {
    std::string name = test.param;
    for (char& c : name) {
        c = std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '_';
    }
    return name;
});

TEST(LibraryTest, NamesAndKeysAreUnique) {
    std::set<std::string> ids;
    std::size_t sizes = 0;
    for (const auto& family : LibraryFamilies()) {
        EXPECT_TRUE(ids.insert(family.id).second) << family.id;
        EXPECT_FALSE(family.name.empty());
        EXPECT_FALSE(family.standard.empty());
        std::set<std::string> names;
        for (const auto& size : family.sizes) {
            EXPECT_TRUE(names.insert(size.name).second) << family.id << " " << size.name;
            const LibraryItem item{family.id, size.name, size.lengths.empty() ? 0.0 : size.lengths.back()};
            const auto read = ReadLibraryKey(LibraryKey(item));
            ASSERT_TRUE(read) << LibraryKey(item);
            EXPECT_EQ(read->family, item.family);
            EXPECT_EQ(read->size, item.size);
            EXPECT_EQ(read->length, item.length);
        }
        sizes += family.sizes.size();
    }
    EXPECT_GT(ids.size(), 120u);
    EXPECT_GT(sizes, 2900u);
}

TEST(LibraryTest, KeysStayTheSame) {
    // Saved assemblies hold these.
    EXPECT_EQ(LibraryKey({"iso-4017", "M8", 30.0}), "library:iso-4017?size=M8&length=30");
    EXPECT_EQ(LibraryKey({"asme-b18.2.1-hex", "1/4-20 UNC", 1.25}), "library:asme-b18.2.1-hex?size=1/4-20 UNC&length=1.25");
    EXPECT_EQ(LibraryKey({"iso-4032", "M8", 0.0}), "library:iso-4032?size=M8");
    // The same parts with a cut thread
    LibraryItem screw{"iso-4017", "M8", 30.0};
    screw.modeledThread = true;
    LibraryItem nut{"iso-4032", "M8", 0.0};
    nut.modeledThread = true;
    EXPECT_EQ(LibraryKey(screw), "library:iso-4017?size=M8&length=30&thread=modeled");
    EXPECT_EQ(LibraryKey(nut), "library:iso-4032?size=M8&thread=modeled");
    for (const auto& item : {screw, nut}) {
        const auto read = ReadLibraryKey(LibraryKey(item));
        ASSERT_TRUE(read);
        EXPECT_TRUE(read->modeledThread);
        EXPECT_EQ(read->size, "M8");
        EXPECT_EQ(read->length, item.length);
        EXPECT_EQ(OrderKey(LibraryKey(item)), LibraryKey({item.family, item.size, item.length}));
    }
    EXPECT_FALSE(ReadLibraryKey("library:iso-4017?size=M8&length=30")->modeledThread);
    EXPECT_EQ(OrderKey("C:/parts/bracket&thread=modeled"), "C:/parts/bracket&thread=modeled") << "Not a part of the library";
    EXPECT_FALSE(ReadLibraryKey("C:/parts/library.spark3d"));
    EXPECT_FALSE(ReadLibraryKey("library:iso-4017"));
    EXPECT_FALSE(ReadLibraryKey("library:iso-4017?size=M8&length=long"));
    EXPECT_FALSE(ReadLibraryKey("library:iso-4017?size=M8&length=nan"));
}

/// One size of each kind of fastener with a thread, with the thread cut.
class CutThreadFamilyTest : public ::testing::TestWithParam<std::string> {};

std::vector<std::string> ThreadedIds() {
    std::vector<std::string> ids;
    for (const auto& family : LibraryFamilies()) {
        if (CanCutThread({family.id, family.sizes.front().name, 1.0})) {
            ids.push_back(family.id);
        }
    }
    return ids;
}

TEST_P(CutThreadFamilyTest, IsOneSolidWithAGroove) {
    const auto& family = *FindLibraryFamily(GetParam());
    const auto& size = family.sizes[family.sizes.size() / 2];
    LibraryItem item{family.id, size.name, size.lengths.empty() ? 0.0 : size.lengths[size.lengths.size() / 4]};
    const auto plain = MakeLibraryPart(item);
    ASSERT_TRUE(plain) << plain.error;
    item.modeledThread = true;
    spark3d::kernel::TopologyHistory cut;
    const auto part = MakeLibraryPart(item, &cut);
    ASSERT_TRUE(part) << part.error;
    EXPECT_FALSE(cut.faces.empty());
    EXPECT_TRUE(KernelAdapter::Validate(part.value).isValid);
    EXPECT_EQ(spark3d::kernel::CountConnectedParts(part.value), 1);
    const double before = KernelAdapter::ComputeVolume(plain.value).value;
    const double after = KernelAdapter::ComputeVolume(part.value).value;
    if (const auto screw = ThreadOfPart(item)) {
        EXPECT_LT(after, before);
        const auto box = KernelAdapter::ComputeBoundingBox(part.value).value;
        EXPECT_NEAR(box.min.z, KernelAdapter::ComputeBoundingBox(plain.value).value.min.z, 0.02);
    } else {
        EXPECT_GT(after, before) << "The ridges reach into the hole of a nut";
    }
}

INSTANTIATE_TEST_SUITE_P(All, CutThreadFamilyTest, ::testing::ValuesIn(ThreadedIds()), [](const auto& info) {
    std::string name = info.param;
    for (char& c : name) {
        c = std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '_';
    }
    return name;
});

TEST(LibraryTest, LagScrewsAndWashersHaveNoThreadToCut) {
    EXPECT_FALSE(CanCutThread({"din-571", "8", 60.0}));
    EXPECT_FALSE(CanCutThread({"iso-7089", "M8", 0.0}));
    EXPECT_TRUE(CanCutThread({"iso-4032", "M8", 0.0}));
    EXPECT_TRUE(CanCutThread({"iso-7379", FindLibraryFamily("iso-7379")->sizes.front().name, 30.0})) << "Below its shoulder";
}

TEST(LibraryTest, PartsHaveReadableNames) {
    EXPECT_EQ(LibraryPartName({"iso-4017", "M8", 30.0}), "Hex head screw ISO 4017 M8 x 30");
    EXPECT_EQ(LibraryPartName({"asme-b18.2.1-hex", "1/4-20 UNC", 1.25}), "Hex cap screw ASME B18.2.1 1/4-20 UNC x 1-1/4 in");
    EXPECT_EQ(LibraryPartName({"steel-ipe", "IPE 100", 2000.0}), "IPE 100 x 2000");
}

TEST(LibraryTest, WhatIsNotThereSaysSo) {
    EXPECT_NE(MakeLibraryPart({"iso-9999", "M8", 30.0}).error.find("iso-9999"), std::string::npos);
    EXPECT_NE(MakeLibraryPart({"iso-4017", "M7", 30.0}).error.find("no size M7"), std::string::npos);
    EXPECT_NE(MakeLibraryPart({"iso-4017", "M8", 0.0}).error.find("needs a length"), std::string::npos);
    EXPECT_NE(MakeLibraryPart({"iso-4017", "M8", 1.0}).error.find("too short"), std::string::npos);
}

TEST(LibraryTest, InchPartsAreBuiltInInches) {
    const auto screw = MakeLibraryPart({"asme-b18.2.1-hex", "1/2-13 UNC", 2.0});
    ASSERT_TRUE(screw) << screw.error;
    const auto box = KernelAdapter::ComputeBoundingBox(screw.value);
    ASSERT_TRUE(box);
    EXPECT_NEAR(box.value.min.z, -50.8, 0.01);
    EXPECT_NEAR(box.value.max.z, 0.3125 * 25.4, 0.01);
    EXPECT_NEAR(box.value.SizeY(), 0.75 * 25.4, 0.01); // Across the flats
}

TEST(LibraryTest, SteelAndBearingsAreInTheLibrary) {
    const auto beam = MakeLibraryPart({"steel-us-w", "W8x31", 120.0});
    ASSERT_TRUE(beam) << beam.error;
    const auto volume = KernelAdapter::ComputeVolume(beam.value);
    ASSERT_TRUE(volume);
    EXPECT_NEAR(volume.value / 16387.064, 9.13 * 120.0, 0.01 * 9.13 * 120.0); // Published area, in^2
    const auto box = KernelAdapter::ComputeBoundingBox(beam.value);
    EXPECT_NEAR(box.value.min.z, 0.0, 0.01);
    EXPECT_NEAR(box.value.max.z, 3048.0, 0.01);
    EXPECT_TRUE(MakeLibraryPart({"bearing-62", "6204", 0.0}));
}

} // namespace
