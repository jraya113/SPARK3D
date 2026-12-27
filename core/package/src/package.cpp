#include "spark3d/package/package.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <utility>

namespace spark3d::package {

namespace {

constexpr std::uint32_t kLocalHeader = 0x04034b50;
constexpr std::uint32_t kDirectoryHeader = 0x02014b50;
constexpr std::uint32_t kEndOfDirectory = 0x06054b50;
constexpr std::size_t kLocalHeaderSize = 30;
constexpr std::size_t kDirectoryHeaderSize = 46;
constexpr std::size_t kEndOfDirectorySize = 22;
constexpr std::size_t kLongestComment = 0xffff;
constexpr unsigned kVersionNeeded = 20;    // Folders and deflate
constexpr unsigned kFirstDay = 0x0021;     // 1 January 1980, the earliest date that a ZIP file can have
constexpr unsigned kEncrypted = 0x0001;
constexpr int kStored = 0;
constexpr int kDeflated = 8;
constexpr std::size_t kMostBytes = std::numeric_limits<std::uint32_t>::max() - 1; // The last value means ZIP64
constexpr std::size_t kMostEntries = 0xfffe;
/// Deflate cannot pack anything tighter, so a larger claim is a lie that would fill the memory.
constexpr std::size_t kBestRatio = 1032;
/// Faster than the usual 6, for almost the same size
constexpr int kDeepest = 1000; // Lists inside each other in a JSON text
constexpr int kLevel = 5;
constexpr std::size_t kStep = std::size_t{1} << 30; // zlib counts in 32 bits.

void Put(std::string& out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out += i < 4 ? static_cast<char>((value >> (8 * i)) & 0xffU) : '\0';
    }
}

std::uint32_t Get(std::string_view bytes, std::size_t at, int count) {
    std::uint32_t value = 0;
    for (int i = 0; i < count; ++i) {
        value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)])) << (8 * i);
    }
    return value;
}

std::uint64_t GetLong(std::string_view bytes, std::size_t at) {
    return Get(bytes, at, 4) | static_cast<std::uint64_t>(Get(bytes, at + 4, 4)) << 32U;
}

/// In the ZIP64 form, which 3MF files use whatever their size, long numbers stand somewhere else and leave this behind.
constexpr std::uint32_t kElsewhere = 0xffffffffU;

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
        if (Get(extra, 0, 2) == 1) {
            return {field};
        }
        extra.remove_prefix(4 + field.size());
    }
    return {};
}

std::uint32_t Crc(std::string_view data) {
    return static_cast<std::uint32_t>(crc32_z(0, reinterpret_cast<const Bytef*>(data.data()), data.size()));
}

std::optional<std::string> Deflate(std::string_view data) {
    z_stream stream{};
    if (deflateInit2(&stream, kLevel, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return std::nullopt;
    }
    std::string out;
    std::string block(1 << 18, '\0');
    int state = Z_OK;
    do {
        const auto part = data.substr(0, kStep);
        data.remove_prefix(part.size());
        stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(part.data())); // zlib does not write there.
        stream.avail_in = static_cast<uInt>(part.size());
        do {
            stream.next_out = reinterpret_cast<Bytef*>(block.data());
            stream.avail_out = static_cast<uInt>(block.size());
            state = deflate(&stream, data.empty() ? Z_FINISH : Z_NO_FLUSH);
            out.append(block.data(), block.size() - stream.avail_out);
        } while (stream.avail_out == 0);
    } while (!data.empty());
    deflateEnd(&stream);
    return state == Z_STREAM_END ? std::optional(std::move(out)) : std::nullopt;
}

/// Empty unless exactly `size` bytes come out.
std::optional<std::string> Inflate(std::string_view packed, std::size_t size) {
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        return std::nullopt;
    }
    std::string out(size, '\0');
    std::size_t written = 0;
    char spare = 0; // Takes a byte too many, and gives zlib somewhere to write when `size` is 0.
    int state = Z_OK;
    while (state == Z_OK) {
        if (stream.avail_in == 0) {
            const auto part = packed.substr(0, kStep);
            packed.remove_prefix(part.size());
            stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(part.data()));
            stream.avail_in = static_cast<uInt>(part.size());
        }
        const std::size_t room = std::min(size - written, kStep);
        stream.next_out = reinterpret_cast<Bytef*>(room > 0 ? out.data() + written : &spare);
        stream.avail_out = static_cast<uInt>(room > 0 ? room : 1);
        const auto before = stream.avail_out;
        state = inflate(&stream, Z_NO_FLUSH);
        const std::size_t made = before - stream.avail_out;
        if (room == 0 && made > 0) {
            break;
        }
        written += made;
    }
    inflateEnd(&stream);
    return state == Z_STREAM_END && written == size ? std::optional(std::move(out)) : std::nullopt;
}

} // namespace

std::optional<std::string> Write(std::span<const Entry> entries) {
    if (entries.size() > kMostEntries) {
        return std::nullopt;
    }
    std::string out;
    std::string directory;
    for (const auto& entry : entries) {
        if (entry.data.size() > kMostBytes || out.size() > kMostBytes || entry.name.size() > 0xffff) {
            return std::nullopt;
        }
        auto packed = Deflate(entry.data);
        if (!packed) {
            return std::nullopt;
        }
        const bool stored = packed->size() >= entry.data.size();
        const std::string_view data = stored ? std::string_view(entry.data) : std::string_view(*packed);
        std::string common; // The part that both headers have
        Put(common, kVersionNeeded, 2);
        Put(common, 0, 2);
        Put(common, stored ? kStored : kDeflated, 2);
        Put(common, 0, 2);
        Put(common, kFirstDay, 2);
        Put(common, Crc(entry.data), 4);
        Put(common, static_cast<std::uint32_t>(data.size()), 4);
        Put(common, static_cast<std::uint32_t>(entry.data.size()), 4);
        Put(common, static_cast<std::uint32_t>(entry.name.size()), 2);
        Put(common, 0, 2);

        Put(directory, kDirectoryHeader, 4);
        Put(directory, kVersionNeeded, 2);
        directory += common;
        Put(directory, 0, 10 - 4);
        Put(directory, 0, 4);
        Put(directory, static_cast<std::uint32_t>(out.size()), 4);
        directory += entry.name;

        Put(out, kLocalHeader, 4);
        out += common;
        out += entry.name;
        out += data;
    }
    const std::size_t start = out.size();
    if (start > kMostBytes || directory.size() > kMostBytes) {
        return std::nullopt;
    }
    out += directory;
    Put(out, kEndOfDirectory, 4);
    Put(out, 0, 4);
    Put(out, static_cast<std::uint32_t>(entries.size()), 2);
    Put(out, static_cast<std::uint32_t>(entries.size()), 2);
    Put(out, static_cast<std::uint32_t>(directory.size()), 4);
    Put(out, static_cast<std::uint32_t>(start), 4);
    Put(out, 0, 2);
    return out;
}

bool IsPackage(std::string_view bytes) {
    return bytes.size() >= 4 && Get(bytes, 0, 4) == kLocalHeader;
}

std::optional<Reader> Reader::Open(std::string_view bytes) {
    if (!IsPackage(bytes) || bytes.size() < kEndOfDirectorySize) {
        return std::nullopt;
    }
    // Another program can have added a comment after the end.
    std::size_t end = bytes.size() - kEndOfDirectorySize;
    const std::size_t last = end > kLongestComment ? end - kLongestComment : 0;
    while (Get(bytes, end, 4) != kEndOfDirectory) {
        if (end == last) {
            return std::nullopt;
        }
        --end;
    }
    std::uint64_t count = Get(bytes, end + 10, 2);
    std::uint64_t start = Get(bytes, end + 16, 4);
    if (count == 0xffffU || start == kElsewhere) {
        constexpr std::size_t kPointerSize = 20;
        constexpr std::size_t kLongEndSize = 56;
        if (end < kPointerSize + kLongEndSize || Get(bytes, end - kPointerSize, 4) != 0x07064b50U) {
            return std::nullopt;
        }
        const std::uint64_t longEnd = GetLong(bytes, end - kPointerSize + 8);
        if (longEnd > end - kPointerSize - kLongEndSize || Get(bytes, static_cast<std::size_t>(longEnd), 4) != 0x06064b50U) {
            return std::nullopt;
        }
        count = GetLong(bytes, static_cast<std::size_t>(longEnd) + 32);
        start = GetLong(bytes, static_cast<std::size_t>(longEnd) + 48);
    }
    if (start > end) {
        return std::nullopt;
    }
    std::size_t at = static_cast<std::size_t>(start);
    Reader reader;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (at > end || end - at < kDirectoryHeaderSize || Get(bytes, at, 4) != kDirectoryHeader) {
            return std::nullopt;
        }
        const std::size_t nameSize = Get(bytes, at + 28, 2);
        const std::size_t next = at + kDirectoryHeaderSize + nameSize + Get(bytes, at + 30, 2) + Get(bytes, at + 32, 2);
        if (next > end) {
            return std::nullopt;
        }
        std::uint64_t size = Get(bytes, at + 24, 4);
        std::uint64_t packedSize = Get(bytes, at + 20, 4);
        std::uint64_t place = Get(bytes, at + 42, 4);
        auto numbers = LongNumbersIn(bytes.substr(at + kDirectoryHeaderSize + nameSize, Get(bytes, at + 30, 2)));
        if (!numbers.Take(size) || !numbers.Take(packedSize) || !numbers.Take(place) || place > end || end - place < kLocalHeaderSize ||
            size > std::numeric_limits<std::size_t>::max()) {
            return std::nullopt;
        }
        const std::size_t header = static_cast<std::size_t>(place);
        if (Get(bytes, header, 4) != kLocalHeader) {
            return std::nullopt;
        }
        const std::size_t data = header + kLocalHeaderSize + Get(bytes, header + 26, 2) + Get(bytes, header + 28, 2);
        if (data > end || end - data < packedSize) {
            return std::nullopt;
        }
        Item item;
        item.name = bytes.substr(at + kDirectoryHeaderSize, nameSize);
        item.method = (Get(bytes, at + 8, 2) & kEncrypted) != 0 ? -1 : static_cast<int>(Get(bytes, at + 10, 2));
        item.crc = Get(bytes, at + 16, 4);
        item.size = static_cast<std::size_t>(size);
        item.packed = bytes.substr(data, static_cast<std::size_t>(packedSize));
        reader.items_.push_back(std::move(item));
        at = next;
    }
    return reader;
}

const Reader::Item* Reader::Find(std::string_view name) const {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& item) { return item.name == name; });
    return it == items_.end() ? nullptr : &*it;
}

std::uint64_t Reader::UnpackedSize() const {
    double size = 0.0; // Lies can add up to more than 64 bits.
    for (const auto& item : items_) {
        size += static_cast<double>(item.size);
    }
    return size < 1.0e18 ? static_cast<std::uint64_t>(size) : std::numeric_limits<std::uint64_t>::max();
}

bool Reader::Has(std::string_view name) const {
    return Find(name) != nullptr;
}

std::optional<std::string> Reader::Read(std::string_view name) const {
    const Item* item = Find(name);
    if (!item) {
        return std::nullopt;
    }
    std::optional<std::string> data;
    if (item->method == kStored && item->packed.size() == item->size) {
        data = std::string(item->packed);
    } else if (item->method == kDeflated && item->size / kBestRatio <= item->packed.size()) {
        data = Inflate(item->packed, item->size);
    }
    if (!data || Crc(*data) != item->crc || (name.ends_with(".json") && IsTooDeep(*data))) {
        return std::nullopt;
    }
    return data;
}

namespace {

/// How far a reader of JSON is: in how many lists, and in which part of a text.
struct Level {
    int depth = 0;
    bool isText = false;
    bool isEscaped = false; // After a backslash
    int digits = 0;         // Still to come of a character written as \u005b
    unsigned code = 0;
};

/// Takes the next character of a text that is JSON. The characters of the texts in it go on to the next
/// level. False when there are too many lists inside each other.
bool Take(std::span<Level> levels, char c) {
    if (levels.empty()) {
        return true;
    }
    Level& me = levels.front();
    const auto inside = levels.subspan(1);
    if (!me.isText) {
        if (c == '"') {
            me.isText = true;
            std::ranges::fill(inside, Level{});
        } else if (c == '[' || c == '{') {
            return ++me.depth <= kDeepest;
        } else if (c == ']' || c == '}') {
            me.depth = std::max(0, me.depth - 1);
        }
        return true;
    }
    if (me.digits > 0) {
        const int digit = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : 0;
        me.code = me.code * 16U + static_cast<unsigned>(digit);
        if (--me.digits > 0) {
            return true;
        }
        c = me.code < 0x80U ? static_cast<char>(me.code) : ' ';
    } else if (me.isEscaped) {
        me.isEscaped = false;
        if (c == 'u') {
            me.digits = 4;
            me.code = 0;
            return true;
        }
        if (c != '"' && c != '\\') {
            c = ' '; // A new line or the like
        }
    } else if (c == '\\') {
        me.isEscaped = true;
        return true;
    } else if (c == '"') {
        me.isText = false;
        return true;
    }
    return Take(inside, c);
}

} // namespace

bool IsTooDeep(std::string_view json) {
    std::array<Level, 4> levels; // Texts that are JSON hold texts that are JSON.
    return !std::ranges::all_of(json, [&](char c) { return Take(levels, c); });
}

std::optional<std::string> DocumentText(std::string_view bytes, std::string& error) {
    if (!IsPackage(bytes)) {
        if (IsTooDeep(bytes)) {
            error = "The document is damaged: its content cannot be read";
            return std::nullopt;
        }
        return std::string(bytes);
    }
    const auto reader = Reader::Open(bytes);
    if (!reader) {
        error = "The document is damaged: its end is missing";
        return std::nullopt;
    }
    if (!reader->Has(kDocumentEntry)) {
        error = "This file is not a SPARK3D document";
        return std::nullopt;
    }
    auto text = reader->Read(kDocumentEntry);
    if (!text) {
        error = "The document is damaged: its content cannot be unpacked";
    }
    return text;
}

} // namespace spark3d::package
