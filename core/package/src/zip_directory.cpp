#include "zip_directory.hpp"

#include "zip_numbers.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <system_error>
#include <utility>

namespace spark3d::package {

namespace {

constexpr std::size_t kLongestComment = 0xffff;
constexpr unsigned kEncrypted = 0x0001;

/// The long numbers of one entry: its size, its packed size and the place of its header, in this order
struct LongNumbers {
    std::string_view bytes; // What is left of them
    /// False when a number should be there and is not
    bool Take(std::uint64_t& number) {
        if (number != kElsewhere) {
            return true;
        }
        if (bytes.size() < 8) {
            return false;
        }
        number = GetLong(bytes, 0);
        bytes.remove_prefix(8);
        return true;
    }
};

/// Finds the long numbers in the extra fields of an entry.
LongNumbers LongNumbersIn(std::string_view extra) {
    while (extra.size() >= 4) {
        const std::string_view field = extra.substr(4, Get(extra, 2, 2));
        if (Get(extra, 0, 2) == kLongNumbersField) {
            return {field};
        }
        extra.remove_prefix(4 + field.size());
    }
    return {};
}

/// Where the directory is
struct Directory {
    std::uint64_t count = 0;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
};

/// Takes the count and the start out of the ZIP64 records, which stand before the usual end.
bool TakeLongEnd(const ZipSource& zip, Directory& out) {
    std::string room;
    if (out.end < kLongPointerSize + kLongEndSize) {
        return false;
    }
    const std::uint64_t pointerAt = out.end - kLongPointerSize;
    const auto pointer = zip.At(pointerAt, kLongPointerSize, room);
    if (!pointer || Get(*pointer, 0, 4) != kLongPointer) {
        return false;
    }
    const std::uint64_t longEnd = GetLong(*pointer, 8);
    if (longEnd > pointerAt - kLongEndSize) {
        return false;
    }
    const auto record = zip.At(longEnd, kLongEndSize, room);
    if (!record || Get(*record, 0, 4) != kLongEnd) {
        return false;
    }
    out.count = GetLong(*record, 32);
    out.start = GetLong(*record, 48);
    return true;
}

std::optional<Directory> FindDirectory(const ZipSource& zip) {
    if (zip.Size() < kEndOfDirectorySize) {
        return std::nullopt;
    }
    // Another program can have added a comment after the end.
    std::string room;
    const std::uint64_t tailSize = std::min<std::uint64_t>(zip.Size(), kEndOfDirectorySize + kLongestComment);
    const std::uint64_t tailAt = zip.Size() - tailSize;
    const auto tail = zip.At(tailAt, tailSize, room);
    if (!tail) {
        return std::nullopt;
    }
    std::size_t end = tail->size() - kEndOfDirectorySize;
    while (Get(*tail, end, 4) != kEndOfDirectory) {
        if (end == 0) {
            return std::nullopt;
        }
        --end;
    }
    Directory out{Get(*tail, end + 10, 2), Get(*tail, end + 16, 4), tailAt + end};
    if ((out.count == kCountElsewhere || out.start == kElsewhere) && !TakeLongEnd(zip, out)) {
        return std::nullopt;
    }
    return out.start <= out.end ? std::optional(out) : std::nullopt;
}

/// Reads the entry at the start of `bytes` and takes it away from there.
std::optional<ZipItem> TakeItem(std::string_view& bytes) {
    if (bytes.size() < kDirectoryHeaderSize || Get(bytes, 0, 4) != kDirectoryHeader) {
        return std::nullopt;
    }
    const std::size_t nameSize = Get(bytes, 28, 2);
    const std::size_t extraSize = Get(bytes, 30, 2);
    const std::size_t all = kDirectoryHeaderSize + nameSize + extraSize + Get(bytes, 32, 2);
    if (all > bytes.size()) {
        return std::nullopt;
    }
    ZipItem item;
    item.name = bytes.substr(kDirectoryHeaderSize, nameSize);
    item.method = (Get(bytes, 8, 2) & kEncrypted) != 0 ? -1 : static_cast<int>(Get(bytes, 10, 2));
    item.crc = Get(bytes, 16, 4);
    item.packedSize = Get(bytes, 20, 4);
    item.size = Get(bytes, 24, 4);
    item.header = Get(bytes, 42, 4);
    auto numbers = LongNumbersIn(bytes.substr(kDirectoryHeaderSize + nameSize, extraSize));
    if (!numbers.Take(item.size) || !numbers.Take(item.packedSize) || !numbers.Take(item.header) ||
        item.size > std::numeric_limits<std::size_t>::max()) {
        return std::nullopt;
    }
    bytes.remove_prefix(all);
    return item;
}

} // namespace

ZipSource::ZipSource(std::filesystem::path file) : file_(std::move(file)) {
    std::error_code failed;
    const auto size = std::filesystem::file_size(file_, failed);
    size_ = failed ? 0 : size;
}

std::optional<std::string_view> ZipSource::At(std::uint64_t start, std::uint64_t count, std::string& room) const {
    if (start > size_ || count > size_ - start || count > std::numeric_limits<std::size_t>::max()) {
        return std::nullopt;
    }
    if (IsInMemory()) {
        return bytes_.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(count));
    }
    std::ifstream file(file_, std::ios::binary);
    room.resize(static_cast<std::size_t>(count));
    file.seekg(static_cast<std::streamoff>(start));
    file.read(room.data(), static_cast<std::streamsize>(count));
    return file ? std::optional<std::string_view>(room) : std::nullopt;
}

std::optional<std::vector<ZipItem>> ReadDirectory(const ZipSource& zip) {
    const auto place = FindDirectory(zip);
    if (!place) {
        return std::nullopt;
    }
    std::string room;
    auto bytes = zip.At(place->start, place->end - place->start, room);
    if (!bytes) {
        return std::nullopt;
    }
    std::vector<ZipItem> items;
    for (std::uint64_t i = 0; i < place->count; ++i) {
        auto item = TakeItem(*bytes);
        if (!item || item->header > place->end || item->packedSize > place->end - item->header) {
            return std::nullopt;
        }
        items.push_back(std::move(*item));
    }
    return items;
}

std::optional<std::string_view> PackedBytes(const ZipSource& zip, const ZipItem& item, std::string& room) {
    const auto header = zip.At(item.header, kLocalHeaderSize, room);
    if (!header || Get(*header, 0, 4) != kLocalHeader) {
        return std::nullopt;
    }
    return zip.At(item.header + kLocalHeaderSize + Get(*header, 26, 2) + Get(*header, 28, 2), item.packedSize, room);
}

} // namespace spark3d::package
