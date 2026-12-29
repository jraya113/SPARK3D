#include "packing.hpp"
#include "spark3d/package/writer.hpp"
#include "zip_directory.hpp"
#include "zip_numbers.hpp"

#include <algorithm>
#include <utility>

namespace spark3d::package {

namespace {

constexpr unsigned kVersionNeeded = 20;     // Folders and deflate
constexpr unsigned kLongVersionNeeded = 45; // ZIP64
constexpr unsigned kFirstDay = 0x0021;      // 1 January 1980, the earliest date that a ZIP file can have
constexpr unsigned kUtf8Name = 0x0800;

/// The number itself, or the sign that it stands somewhere else
std::uint64_t Short(std::uint64_t number, bool isLong) {
    return isLong ? kElsewhere : number;
}

/// An extra field with long numbers. Nothing when there are none.
std::string LongField(std::initializer_list<std::uint64_t> numbers) {
    std::string out;
    if (numbers.size() > 0) {
        Put(out, kLongNumbersField, 2);
        Put(out, numbers.size() * 8, 2);
        for (const std::uint64_t number : numbers) {
            Put(out, number, 8);
        }
    }
    return out;
}

/// The part that both headers have, from the version to the size of the extra fields
std::string Common(const PackedEntry& entry, bool isLong, bool needsLong, std::size_t extraSize) {
    const bool isAscii = std::ranges::all_of(entry.name, [](char c) { return static_cast<unsigned char>(c) < 0x80U; });
    std::string out;
    Put(out, needsLong ? kLongVersionNeeded : kVersionNeeded, 2);
    Put(out, isAscii ? 0U : kUtf8Name, 2);
    Put(out, static_cast<std::uint64_t>(entry.method), 2);
    Put(out, 0, 2);
    Put(out, kFirstDay, 2);
    Put(out, entry.crc, 4);
    Put(out, Short(entry.packed.size(), isLong), 4);
    Put(out, Short(entry.size, isLong), 4);
    Put(out, entry.name.size(), 2);
    Put(out, extraSize, 2);
    return out;
}

} // namespace

std::optional<PackedEntry> Pack(const Entry& entry) {
    auto packed = Deflate(entry.data);
    if (!packed) {
        return std::nullopt;
    }
    PackedEntry out;
    out.name = entry.name;
    out.schemaVersion = entry.schemaVersion;
    out.crc = Crc(entry.data);
    out.size = entry.data.size();
    const bool stored = packed->size() >= entry.data.size();
    out.method = stored ? kStored : kDeflated;
    out.packed = stored ? entry.data : std::move(*packed);
    return out;
}

bool Writer::Add(const PackedEntry& entry) {
    constexpr std::size_t kLongestName = 0xffff;
    if (entry.name.size() > kLongestName) {
        return false;
    }
    const std::uint64_t place = out_.size();
    const bool isLong = entry.size >= longFrom_ || entry.packed.size() >= longFrom_;
    const bool isFar = place >= longFrom_;
    const std::string sizes = isLong ? LongField({entry.size, entry.packed.size()}) : std::string();
    const std::string all = isLong && isFar ? LongField({entry.size, entry.packed.size(), place}) : isFar ? LongField({place}) : sizes;

    Put(directory_, kDirectoryHeader, 4);
    Put(directory_, isLong || isFar ? kLongVersionNeeded : kVersionNeeded, 2);
    directory_ += Common(entry, isLong, isLong || isFar, all.size());
    Put(directory_, 0, 10);
    Put(directory_, Short(place, isFar), 4);
    directory_ += entry.name;
    directory_ += all;

    Put(out_, kLocalHeader, 4);
    out_ += Common(entry, isLong, isLong, sizes.size());
    out_ += entry.name;
    out_ += sizes;
    out_ += entry.packed;
    ++count_;
    return true;
}

std::string Writer::Finish() && {
    const std::uint64_t start = out_.size();
    const bool isFar = start >= longFrom_ || directory_.size() >= longFrom_;
    const bool isMany = count_ >= kCountElsewhere;
    out_ += directory_;
    if (isFar || isMany) {
        const std::uint64_t longEnd = out_.size();
        Put(out_, kLongEnd, 4);
        Put(out_, kLongEndSize - 12, 8); // Without this number and the one before
        Put(out_, kLongVersionNeeded, 2);
        Put(out_, kLongVersionNeeded, 2);
        Put(out_, 0, 8);
        Put(out_, count_, 8);
        Put(out_, count_, 8);
        Put(out_, directory_.size(), 8);
        Put(out_, start, 8);
        Put(out_, kLongPointer, 4);
        Put(out_, 0, 4);
        Put(out_, longEnd, 8);
        Put(out_, 1, 4);
    }
    const std::uint64_t count = isMany ? kCountElsewhere : count_;
    Put(out_, kEndOfDirectory, 4);
    Put(out_, 0, 4);
    Put(out_, count, 2);
    Put(out_, count, 2);
    Put(out_, Short(directory_.size(), isFar), 4);
    Put(out_, Short(start, isFar), 4);
    Put(out_, 0, 2);
    return std::move(out_);
}

} // namespace spark3d::package
