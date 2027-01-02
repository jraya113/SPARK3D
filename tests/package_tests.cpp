// The ZIP file that SPARK3D's own files are: its list of entries with checksums, long numbers, and reading single entries.
#include "packing.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/manifest.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/package/safe_file.hpp"
#include "spark3d/package/sha256.hpp"
#include "spark3d/package/writer.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <thread>
#endif

namespace {

namespace fs = std::filesystem;
using namespace spark3d::package;
using nlohmann::json;

std::vector<Entry> Sample() {
    return {{"document.json", R"({"format":"SPARK3D document"})", 3},
            {"shapes/shapes.json", R"({"version":2})", 2},
            {"shapes/1.brep", std::string(5000, 'b') + "end"}};
}

std::string Bytes(const std::vector<Entry>& entries, Kind kind = Kind::Part) {
    return WriteContainer(kind, entries).value_or(std::string());
}

class PackageFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / (std::string("spark3d_package_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
    }
    void TearDown() override { fs::remove_all(folder); }

    fs::path Save(const std::string& bytes) const {
        const fs::path file = folder / "a.SPARK";
        std::ofstream(file, std::ios::binary) << bytes;
        return file;
    }

    static std::string Content(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    int FileCount() const { return static_cast<int>(std::distance(fs::directory_iterator(folder), fs::directory_iterator())); }

    fs::path folder;
};

TEST(PackingTest, WhatNothingRealPacksSoWellIsRefused) {
    constexpr std::uint64_t kGiB = std::uint64_t{1} << 30;
    EXPECT_TRUE(IsPlausible(1000, 1000 * 1000)) << "a small text that repeats itself";
    EXPECT_FALSE(IsPlausible(1000, 2000 * 1000)) << "more than the method can do";
    EXPECT_TRUE(IsPlausible(kGiB / 1000, kGiB)) << "still small enough to look at";
    EXPECT_FALSE(IsPlausible(4 * kGiB / 1000, 4 * kGiB)) << "a few bytes that fill the memory";
    EXPECT_TRUE(IsPlausible(4 * kGiB / 20, 4 * kGiB)) << "a very large model";
}

TEST(PackingTest, TextsComeBackAsTheyWere) {
    std::string text;
    for (int i = 0; i < 100000; ++i) {
        text += std::to_string(i);
    }
    for (const std::string& content : {std::string(), std::string("a"), text}) {
        const auto packed = Deflate(content);
        ASSERT_TRUE(packed);
        EXPECT_EQ(Inflate(*packed, content.size()), content);
        EXPECT_FALSE(Inflate(*packed, content.size() + 1));
        EXPECT_FALSE(Inflate(std::string_view(*packed).substr(0, packed->size() - 1), content.size()));
    }
}

TEST(JsonNumbersTest, AVersionThatNoProgramWritesCountsAsTheFirst) {
    EXPECT_EQ(VersionIn(json{{"version", 3}}), 3);
    EXPECT_EQ(VersionIn(json::object()), 1);
    EXPECT_EQ(VersionIn(json{{"version", "3"}}), 1);
    EXPECT_EQ(VersionIn(json{{"version", 2.5}}), 1);
    EXPECT_EQ(VersionIn(json{{"version", -4}}), 1);
    EXPECT_EQ(VersionIn(json{{"version", 4294967299}}), 1) << "3 when only its lower half is read";
}

} // namespace

TEST(PackageTest, ChecksumsAreThoseOfTheStandard) {
    EXPECT_EQ(Sha256(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(Sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_EQ(Sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    EXPECT_EQ(Sha256(std::string(1'000'000, 'a')), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(PackageTest, TheSameEntriesGiveTheSameBytes) {
    const std::string first = Bytes(Sample());
    ASSERT_FALSE(first.empty());
    EXPECT_EQ(Sha256(first), Sha256(Bytes(Sample())));
}

TEST(PackageTest, TheManifestListsEveryEntry) {
    const std::string bytes = Bytes(Sample(), Kind::Assembly);
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    EXPECT_EQ(reader->Names(), (std::vector<std::string>{"manifest.json", "document.json", "shapes/shapes.json", "shapes/1.brep"}));
    ASSERT_NE(reader->Listed(), nullptr);
    EXPECT_EQ(reader->Listed()->kind, Kind::Assembly);
    const json j = json::parse(reader->Read(kManifestEntry).value());
    EXPECT_EQ(j.at("format"), "SPARK3D_CONTAINER");
    EXPECT_EQ(j.at("container_version"), 1);
    EXPECT_EQ(j.at("kind"), "assembly");
    ASSERT_EQ(j.at("entries").size(), 3U);
    for (const auto& entry : Sample()) {
        const auto& listed = j.at("entries").at(entry.name);
        EXPECT_EQ(listed.at("sha256"), Sha256(entry.data));
        EXPECT_EQ(listed.at("bytes"), entry.data.size());
        EXPECT_EQ(listed.value("schema_version", 0), entry.schemaVersion);
        EXPECT_EQ(reader->Read(entry.name), entry.data);
    }
    EXPECT_EQ(j.at("entries").at("shapes/1.brep").at("role"), "brep_cache");
}

TEST(PackageTest, AnEntryThatIsNotTheListedOneIsNotRead) {
    // The ZIP file itself is whole: only the manifest knows the difference.
    auto entry = Pack({"shapes/1.brep", "changed"});
    auto good = Pack({"document.json", "{}"});
    ASSERT_TRUE(entry && good);
    entry->sha256 = Sha256("the shape");
    good->sha256 = Sha256("{}");
    const std::string bytes = WriteContainer(Kind::Part, std::vector<PackedEntry>{*good, *entry}).value();
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    EXPECT_FALSE(reader->Read("shapes/1.brep"));
    EXPECT_EQ(reader->Read("document.json"), "{}");
}

TEST(PackageTest, OneWrongBitIsFound) {
    std::string bytes = Bytes({{"a.brep", "0123456789"}}); // Too short to be packed
    const auto place = bytes.find("0123456789");
    ASSERT_NE(place, std::string::npos);
    bytes[place + 4] = static_cast<char>(bytes[place + 4] ^ 1);
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    EXPECT_FALSE(reader->Read("a.brep"));
}

TEST(PackageTest, AFileOfANewerVersionIsRefusedWithAReason) {
    const std::string list = R"({"format":"SPARK3D_CONTAINER","container_version":999})";
    const std::string bytes = Write(std::vector<Entry>{{"manifest.json", list}, {"document.json", "{}"}}).value();
    std::string problem;
    EXPECT_FALSE(Reader::Open(bytes, &problem));
    EXPECT_NE(problem.find("newer version"), std::string::npos) << problem;
    problem.clear();
    EXPECT_FALSE(DocumentText(bytes, problem));
    EXPECT_NE(problem.find("newer version"), std::string::npos) << problem;
}

TEST(PackageTest, FilesWithoutAManifestOrWithADamagedOneStillOpen) {
    for (const char* list : {"", "no JSON", "[]", R"({"format":"another program","container_version":7})",
                             R"({"format":"SPARK3D_CONTAINER","container_version":1,"kind":"boat","entries":{}})",
                             R"({"format":"SPARK3D_CONTAINER","container_version":1,"kind":"part","entries":{"document.json":{"sha256":"x","bytes":2}}})",
                             R"({"format":"SPARK3D_CONTAINER","container_version":1e300})"}) {
        std::vector<Entry> entries{{"document.json", "{}"}};
        if (*list != '\0') {
            entries.push_back({"manifest.json", list});
        }
        const std::string bytes = Write(entries).value();
        const auto reader = Reader::Open(bytes);
        ASSERT_TRUE(reader) << list;
        EXPECT_EQ(reader->Listed(), nullptr) << list;
        EXPECT_EQ(reader->Read("document.json"), "{}") << list;
    }
}

TEST(PackageTest, LongNumbersComeBack) {
    // From 100 bytes on, every size and place is written in the ZIP64 form.
    Writer writer(100);
    const auto entries = Sample();
    for (const auto& entry : entries) {
        ASSERT_TRUE(writer.Add(Pack(entry).value()));
    }
    const std::string bytes = std::move(writer).Finish();
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    for (const auto& entry : entries) {
        EXPECT_EQ(reader->Read(entry.name), entry.data);
    }
}

TEST(PackageTest, MoreEntriesThanAnOrdinaryZipFileCanHave) {
    Writer writer;
    PackedEntry entry = Pack({"", "x"}).value();
    constexpr int kCount = 65'540;
    for (int i = 0; i < kCount; ++i) {
        entry.name = std::to_string(i);
        ASSERT_TRUE(writer.Add(entry));
    }
    const std::string bytes = std::move(writer).Finish();
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    EXPECT_EQ(reader->Names().size(), static_cast<std::size_t>(kCount));
    EXPECT_EQ(reader->Read("65539"), "x");
}

TEST(PackageTest, NamesCanHaveLettersOfAnyLanguage) {
    const std::string name = "parts/Zahnr\xC3\xA4" "der/document.json";
    const std::string bytes = Bytes({{name, "{}"}});
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    EXPECT_EQ(reader->Read(name), "{}");
    EXPECT_EQ(static_cast<unsigned char>(bytes[bytes.find(name) - 30 + 7]), 0x08U) << "The sign for UTF-8 is missing";
}

TEST(PackageTest, EntriesMoveToAnotherFileWithoutUnpacking) {
    const std::string bytes = Bytes(Sample());
    const auto reader = Reader::Open(bytes);
    ASSERT_TRUE(reader);
    std::vector<PackedEntry> copies;
    for (const auto& entry : Sample()) {
        copies.push_back(reader->ReadPacked(entry.name).value());
    }
    EXPECT_EQ(WriteContainer(Kind::Part, copies), bytes);
    EXPECT_FALSE(reader->ReadPacked("nothing"));
}

TEST_F(PackageFileTest, AFileOnTheDiskGivesTheSameAsTheMemory) {
    const std::string bytes = Bytes(Sample());
    const auto file = Save(bytes);
    const auto reader = Reader::OpenFile(file);
    ASSERT_TRUE(reader);
    for (const auto& entry : Sample()) {
        EXPECT_EQ(reader->Read(entry.name), entry.data);
    }
    fs::rename(file, folder / "b.SPARK"); // It is not held open.
    EXPECT_FALSE(reader->Read("document.json"));

    EXPECT_FALSE(Reader::OpenFile(folder / "missing.SPARK"));
    for (const std::size_t length : {std::size_t{0}, std::size_t{3}, std::size_t{30}, bytes.size() / 2, bytes.size() - 1}) {
        std::string problem;
        EXPECT_FALSE(Reader::OpenFile(Save(bytes.substr(0, length)), &problem)) << length;
        EXPECT_FALSE(problem.empty());
    }
}

TEST_F(PackageFileTest, ALargeEntryIsLeftAloneUntilItIsAskedFor) {
    constexpr std::size_t kLarge = 50'000'000;
    std::string large(kLarge, '\0');
    std::uint32_t number = 1;
    for (char& c : large) { // Cannot be packed, so its bytes stand in the file as they are.
        number = number * 1664525U + 1013904223U;
        c = static_cast<char>(number >> 24U);
    }
    std::string bytes = Bytes({{"document.json", "{}"}, {"cae/result.bin", std::move(large)}});
    ASSERT_GT(bytes.size(), kLarge);
    // Nothing of the large entry is right any more, not even its header, and nobody notices.
    const auto header = bytes.find("cae/result.bin") - 30;
    for (std::size_t at = header; at < header + kLarge; ++at) {
        bytes[at] = '\0';
    }
    const auto reader = Reader::OpenFile(Save(bytes));
    ASSERT_TRUE(reader);
    ASSERT_NE(reader->Listed(), nullptr);
    EXPECT_EQ(reader->Listed()->Find("cae/result.bin")->bytes, kLarge);
    EXPECT_EQ(reader->Read("document.json"), "{}");
    EXPECT_FALSE(reader->Read("cae/result.bin"));
}

TEST_F(PackageFileTest, SavingLeavesNoOtherFile) {
    const auto file = folder / "a.SPARK";
    ASSERT_EQ(WriteSafely(file, "one"), "");
    ASSERT_EQ(WriteSafely(file, "two"), "");
    EXPECT_EQ(Content(file), "two");
    EXPECT_EQ(FileCount(), 1);
}

TEST_F(PackageFileTest, ASaveThatFailsLeavesTheOldFile) {
    // A folder of the same name cannot be replaced, and what is in it stays.
    const auto file = folder / "a.SPARK";
    fs::create_directories(file);
    std::ofstream(file / "inside") << "old";
    EXPECT_NE(WriteSafely(file, "new"), "");
    EXPECT_EQ(Content(file / "inside"), "old");
    EXPECT_EQ(FileCount(), 1) << "An unfinished file is left";
    EXPECT_NE(WriteSafely(folder / "missing" / "a.SPARK", "new"), "");
}

TEST_F(PackageFileTest, TheBackupIsTheFileBeforeTheLastSave) {
    const auto file = folder / "a.SPARK";
    fs::path backup = file;
    backup += ".bak";
    const std::string first = Bytes({{"document.json", "1"}});
    const std::string second = Bytes({{"document.json", "2"}});
    ASSERT_EQ(WriteSafely(file, first, Backup::Keep), "");
    EXPECT_FALSE(fs::exists(backup)) << "There was nothing to keep";
    ASSERT_EQ(WriteSafely(file, second, Backup::Keep), "");
    EXPECT_EQ(Content(backup), first);
    EXPECT_EQ(Content(file), second);
    // A damaged file is no backup.
    std::ofstream(file, std::ios::binary | std::ios::trunc) << second.substr(0, 40);
    ASSERT_EQ(WriteSafely(file, first, Backup::Keep), "");
    EXPECT_EQ(Content(backup), first);
    EXPECT_EQ(FileCount(), 2);
}

TEST_F(PackageFileTest, AVeryLongNameCanBeSaved) {
    std::size_t length = 240;
#ifdef _WIN32
    length = 259 - (folder / ".SPARK").native().size(); // The longest path that Windows allows
#endif
    const auto file = folder / (std::string(length, 'n') + ".SPARK");
    EXPECT_EQ(WriteSafely(file, "one"), "");
    EXPECT_EQ(WriteSafely(file, "two"), "");
    EXPECT_EQ(Content(file), "two");
    EXPECT_EQ(FileCount(), 1);
}

TEST_F(PackageFileTest, AFileThatCannotBeReadIsNotCalledDamaged) {
#ifdef _WIN32
    const auto file = Save("old");
    HANDLE other = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    ASSERT_NE(other, INVALID_HANDLE_VALUE);
#else
    const fs::path file = "/sys/bus/platform/uevent"; // On Linux not even the administrator can read this one.
    if (!fs::exists(file)) {
        GTEST_SKIP() << "every file can be read here";
    }
#endif
    std::string problem;
    EXPECT_FALSE(Reader::OpenFile(file, &problem));
    EXPECT_EQ(problem.find("damaged"), std::string::npos) << problem;
    EXPECT_NE(problem.find("cannot be read"), std::string::npos) << problem;
#ifdef _WIN32
    CloseHandle(other);
#endif
}

#ifdef _WIN32
TEST_F(PackageFileTest, APathThatIsTooLongIsRefusedWithAReason) {
    const auto file = folder / (std::string(240, 'n') + ".SPARK");
    EXPECT_NE(WriteSafely(file, "x").find("too long"), std::string::npos);
    EXPECT_EQ(FileCount(), 0) << "An unfinished file is left";
}

// Virus scanners and the search look into new files, and nobody can replace them meanwhile.
TEST_F(PackageFileTest, SavingWaitsForAnotherProgramThatReadsTheFile) {
    const auto file = Save("old");
    const auto open = [&]() { return CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); };
    HANDLE other = open();
    ASSERT_NE(other, INVALID_HANDLE_VALUE);
    std::thread reader([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CloseHandle(other);
    });
    EXPECT_EQ(WriteSafely(file, "new"), "");
    reader.join();
    EXPECT_EQ(Content(file), "new");

    // A program that keeps the file gets it, and the old content stays.
    other = open();
    ASSERT_NE(other, INVALID_HANDLE_VALUE);
    EXPECT_NE(WriteSafely(file, "newer").find("Another program"), std::string::npos);
    CloseHandle(other);
    EXPECT_EQ(Content(file), "new");
    EXPECT_EQ(FileCount(), 1) << "An unfinished file is left";
}
#endif
