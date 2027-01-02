#include "packing.hpp"

#include "spark3d/package/package.hpp"
#include "spark3d/package/sha256.hpp"
#include "zip_directory.hpp"

#include <zlib.h>

#include <algorithm>
#include <utility>

namespace spark3d::package {

namespace {

/// Faster than the usual 6, for almost the same size
constexpr int kLevel = 5;
/// Deflate cannot pack anything tighter, so a larger claim is a lie that would fill the memory.
constexpr std::size_t kBestRatio = 1032;
/// Models pack about 3 to 10 times smaller. An entry that is this large and packs far better holds nothing but a way to
/// fill the memory.
constexpr std::uint64_t kLarge = std::uint64_t{1} << 30;
constexpr std::uint64_t kBestLargeRatio = 100;
constexpr std::size_t kStep = std::size_t{1} << 30; // zlib counts in 32 bits.

/// Gives the memory of zlib back on every way out, also when there is not enough for the result.
class Stream {
public:
    explicit Stream(int (*end)(z_stream*)) : end_(end) {}
    ~Stream() { end_(&stream); }
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    z_stream stream{};

private:
    int (*end_)(z_stream*);
};

} // namespace

bool IsPlausible(std::size_t packed, std::uint64_t size) {
    return size / kBestRatio <= packed && (size <= kLarge || size / kBestLargeRatio <= packed);
}

std::uint32_t Crc(std::string_view data) {
    return static_cast<std::uint32_t>(crc32_z(0, reinterpret_cast<const Bytef*>(data.data()), data.size()));
}

std::optional<std::string> Deflate(std::string_view data) {
    Stream packing(deflateEnd);
    z_stream& stream = packing.stream;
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
    return state == Z_STREAM_END ? std::optional(std::move(out)) : std::nullopt;
}

std::optional<std::string> Inflate(std::string_view packed, std::size_t size) {
    Stream unpacking(inflateEnd);
    z_stream& stream = unpacking.stream;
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
    return state == Z_STREAM_END && written == size ? std::optional(std::move(out)) : std::nullopt;
}

std::optional<std::string> Unpack(const PackedEntry& entry) {
    return Unpack(entry, entry.packed);
}

std::optional<std::string> Unpack(const PackedEntry& entry, std::string_view packed) {
    std::optional<std::string> data;
    if (entry.method == kStored && packed.size() == entry.size) {
        data = std::string(packed);
    } else if (entry.method == kDeflated && IsPlausible(packed.size(), entry.size)) {
        data = Inflate(packed, static_cast<std::size_t>(entry.size));
    }
    const bool isGood = data && Crc(*data) == entry.crc && !(entry.name.ends_with(".json") && IsTooDeep(*data)) &&
                        (entry.sha256.empty() || Sha256(*data) == entry.sha256);
    return isGood ? std::move(data) : std::nullopt;
}

} // namespace spark3d::package
