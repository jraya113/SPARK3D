// Searches for files that crash a reader, with libFuzzer: it keeps the damaged files that reach new lines of
// the program, and goes on from those. scripts/search_damaged_files.py runs it for all readers.
//
//   spark3d_damage_search --reader=dxf -max_total_time=60 folder    searches, and keeps good files in the folder
//   spark3d_damage_search --reader=dxf crash-1234                   repeats one file
//   spark3d_damage_search --samples=folder                          writes the undamaged files, by reader
#include "file_readers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <string_view>

namespace {

namespace fs = std::filesystem;
using spark3d::tests::FileReader;
using spark3d::tests::FileReaders;

const FileReader* reader = nullptr;
fs::path file;

fs::path TemporaryFolder() {
    const auto folder = fs::temp_directory_path() / ("spark3d_damage_search_" + std::to_string(std::random_device{}()));
    fs::create_directories(folder);
    return folder;
}

[[noreturn]] void WriteSamples(const fs::path& folder) {
    const auto work = TemporaryFolder();
    for (const auto& r : FileReaders()) {
        fs::create_directories(folder / r.name);
        int number = 0;
        for (const auto& bytes : r.samples(work)) {
            spark3d::tests::WriteBytes(folder / r.name / ("sample" + std::to_string(number++) + std::string(r.ending)), bytes);
        }
    }
    fs::remove_all(work);
    std::exit(0);
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int* argc, char*** argv) {
    constexpr std::string_view kReader = "--reader=";
    constexpr std::string_view kSamples = "--samples=";
    for (int i = 1; i < *argc; ++i) {
        const std::string_view argument = (*argv)[i];
        if (argument.starts_with(kSamples)) {
            WriteSamples(fs::path(argument.substr(kSamples.size())));
        }
        if (argument.starts_with(kReader)) {
            const auto name = argument.substr(kReader.size());
            const auto it = std::ranges::find(FileReaders(), name, &FileReader::name);
            reader = it == FileReaders().end() ? nullptr : &*it;
        }
    }
    if (reader == nullptr) {
        std::cerr << "Say which reader, such as --reader=dxf. There are:";
        for (const auto& r : FileReaders()) {
            std::cerr << ' ' << r.name;
        }
        std::cerr << '\n';
        std::exit(1);
    }
    file = TemporaryFolder() / ("damaged" + std::string(reader->ending));
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string bytes(data, data + size);
    spark3d::tests::WriteBytes(file, bytes);
    static_cast<void>(reader->read(bytes, file));
    return 0;
}
