#include "spark3d/io/avi_writer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace spark3d::io {

namespace {

// The sizes in the file have 32 bits, and many players read only the first 2 GB.
constexpr std::uint64_t kMostBytes = 2'000'000'000;
constexpr std::uint32_t kChunkHeader = 8;
constexpr std::uint32_t kHasIndex = 0x10;
constexpr std::uint32_t kKeyFrame = 0x10;
constexpr std::uint32_t kMainHeader = 56;
constexpr std::uint32_t kStreamHeader = 56;
constexpr std::uint32_t kPictureHeader = 40;
constexpr std::uint32_t kStreamList = 4 + kChunkHeader + kStreamHeader + kChunkHeader + kPictureHeader;
constexpr std::uint32_t kHeaderList = 4 + kChunkHeader + kMainHeader + kChunkHeader + kStreamList;

} // namespace

kernel::Result<AviWriter> AviWriter::Create(const std::filesystem::path& file, int width, int height, int framesPerSecond) {
    using Out = kernel::Result<AviWriter>;
    if (width < 1 || height < 1 || width > 0x7fff || height > 0x7fff || framesPerSecond < 1) {
        return Out::Failure("This size or speed is not possible for a video");
    }
    AviWriter writer;
    writer.file_.open(file, std::ios::binary | std::ios::trunc);
    writer.width_ = width;
    writer.height_ = height;
    writer.framesPerSecond_ = framesPerSecond;
    writer.WriteHeader(); // Finish fills in the numbers.
    if (!writer.file_) {
        return Out::Failure("Cannot write the video file");
    }
    return Out::Success(std::move(writer));
}

std::string AviWriter::AddFrame(std::span<const std::uint8_t> jpeg) {
    if (jpeg.size() < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) {
        return "A frame of the video is not a JPEG picture";
    }
    if (written_ + jpeg.size() + index_.size() * 16 > kMostBytes) {
        return "The video is too long for one file. Make it shorter or smaller";
    }
    const auto size = static_cast<std::uint32_t>(jpeg.size());
    WriteTag("00dc");
    Write32(size);
    file_.write(reinterpret_cast<const char*>(jpeg.data()), static_cast<std::streamsize>(jpeg.size()));
    if (size % 2 != 0) {
        file_.put('\0');
    }
    index_.push_back({static_cast<std::uint32_t>(written_) + 4, size}); // Counted from the word "movi"
    written_ += kChunkHeader + size + size % 2;
    largest_ = std::max(largest_, size);
    return file_ ? std::string() : "Cannot write the video file. The disk may be full";
}

std::string AviWriter::Finish() {
    if (index_.empty()) {
        return "The video has no frames";
    }
    WriteTag("idx1");
    Write32(static_cast<std::uint32_t>(index_.size() * 16));
    for (const auto& frame : index_) {
        WriteTag("00dc");
        Write32(kKeyFrame);
        Write32(frame.offset);
        Write32(frame.size);
    }
    file_.seekp(0);
    WriteHeader();
    file_.close();
    return file_ ? std::string() : "Cannot write the video file. The disk may be full";
}

void AviWriter::WriteHeader() {
    const auto frames = static_cast<std::uint32_t>(index_.size());
    const auto width = static_cast<std::uint32_t>(width_);
    const auto height = static_cast<std::uint32_t>(height_);
    const auto perSecond = static_cast<std::uint32_t>(framesPerSecond_);
    const auto movie = static_cast<std::uint32_t>(4 + written_);
    WriteTag("RIFF");
    Write32(4 + kChunkHeader + kHeaderList + kChunkHeader + movie + (frames > 0 ? kChunkHeader + 16 * frames : 0));
    WriteTag("AVI ");

    WriteTag("LIST");
    Write32(kHeaderList);
    WriteTag("hdrl");
    WriteTag("avih");
    Write32(kMainHeader);
    Write32(1'000'000 / perSecond); // Microseconds for each frame
    Write32(largest_ * perSecond);
    Write32(0);
    Write32(kHasIndex);
    Write32(frames);
    Write32(0);
    Write32(1); // Streams
    Write32(largest_);
    Write32(width);
    Write32(height);
    for (int i = 0; i < 4; ++i) {
        Write32(0);
    }

    WriteTag("LIST");
    Write32(kStreamList);
    WriteTag("strl");
    WriteTag("strh");
    Write32(kStreamHeader);
    WriteTag("vids");
    WriteTag("MJPG");
    for (int i = 0; i < 3; ++i) {
        Write32(0);
    }
    Write32(1); // Frames in this many seconds
    Write32(perSecond);
    Write32(0);
    Write32(frames);
    Write32(largest_);
    Write32(0xffffffff); // The usual quality
    Write32(0);
    for (const int edge : {0, 0, width_, height_}) {
        Write16(static_cast<std::uint16_t>(edge));
    }
    WriteTag("strf");
    Write32(kPictureHeader);
    Write32(kPictureHeader);
    Write32(width);
    Write32(height);
    Write16(1);  // Planes
    Write16(24); // Bits per pixel
    WriteTag("MJPG");
    Write32(width * height * 3);
    for (int i = 0; i < 4; ++i) {
        Write32(0);
    }

    WriteTag("LIST");
    Write32(movie);
    WriteTag("movi");
}

void AviWriter::Write32(std::uint32_t value) {
    const std::array<char, 4> bytes{static_cast<char>(value & 0xff), static_cast<char>((value >> 8) & 0xff),
                                    static_cast<char>((value >> 16) & 0xff), static_cast<char>((value >> 24) & 0xff)};
    file_.write(bytes.data(), bytes.size());
}

void AviWriter::Write16(std::uint16_t value) {
    file_.put(static_cast<char>(value & 0xff));
    file_.put(static_cast<char>(value >> 8));
}

void AviWriter::WriteTag(const char* tag) {
    file_.write(tag, 4);
}

} // namespace spark3d::io
