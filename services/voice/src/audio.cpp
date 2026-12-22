#include "spark3d/services/voice/audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace spark3d::services::voice {

namespace {

constexpr std::size_t kBlock = kSpeechRateHz / 50; // 20 ms
constexpr std::size_t kBefore = 15 * kBlock;       // 0.3 s
constexpr int kStartBlocks = 3;                    // A click is shorter than speech
constexpr int kVoicedBlocks = 8;
constexpr int kEndBlocks = 35;                       // 0.7 s
constexpr std::size_t kLongest = 25 * kSpeechRateHz; // Whisper hears 30 s at once

template <typename T>
T Read(const char* at) {
    T value;
    std::memcpy(&value, at, sizeof(T));
    return value;
}

std::size_t SizeOf(SampleFormat format) {
    return format == SampleFormat::UInt8 ? 1 : format == SampleFormat::Int16 ? 2 : 4;
}

/// From -1 to 1.
double Sample(const char* at, SampleFormat format) {
    switch (format) {
        case SampleFormat::UInt8: return (Read<std::uint8_t>(at) - 128.0) / 128.0;
        case SampleFormat::Int16: return Read<std::int16_t>(at) / 32768.0;
        case SampleFormat::Int32: return Read<std::int32_t>(at) / 2147483648.0;
        case SampleFormat::Float: return static_cast<double>(Read<float>(at));
    }
    return 0.0;
}

std::int16_t ToInt16(double value) {
    return static_cast<std::int16_t>(std::lround(std::clamp(value, -1.0, 1.0) * 32767.0));
}

} // namespace

AudioConverter::AudioConverter(int rateHz, int channels, SampleFormat format)
    : step_(static_cast<double>(std::max(rateHz, 1)) / kSpeechRateHz), channels_(static_cast<std::size_t>(std::max(channels, 1))), format_(format) {}

std::vector<std::int16_t> AudioConverter::Convert(const char* data, std::size_t bytes) {
    rest_.insert(rest_.end(), data, data + bytes);
    const std::size_t size = SizeOf(format_);
    const std::size_t frame = size * channels_;
    const std::size_t frames = rest_.size() / frame;
    std::vector<std::int16_t> out;
    out.reserve(static_cast<std::size_t>(static_cast<double>(frames) / step_) + 1);
    for (std::size_t i = 0; i < frames; ++i) {
        double value = 0.0;
        for (std::size_t c = 0; c < channels_; ++c) {
            value += Sample(rest_.data() + i * frame + c * size, format_);
        }
        value /= static_cast<double>(channels_);
        if (step_ >= 1.0) {
            // The average over the time of one output sample also takes away the sounds that are too high for it.
            double left = 1.0;
            while (weight_ + left >= step_) {
                const double part = step_ - weight_;
                out.push_back(ToInt16((sum_ + value * part) / step_));
                left -= part;
                sum_ = weight_ = 0.0;
            }
            sum_ += value * left;
            weight_ += left;
        } else {
            for (; position_ < 1.0; position_ += step_) {
                out.push_back(ToInt16(previous_ + (value - previous_) * position_));
            }
            position_ -= 1.0;
            previous_ = value;
        }
    }
    rest_.erase(rest_.begin(), rest_.begin() + static_cast<std::ptrdiff_t>(frames * frame));
    return out;
}

std::optional<std::vector<std::int16_t>> PhraseDetector::Add(const std::vector<std::int16_t>& samples) {
    std::vector<std::vector<std::int16_t>> done;
    for (const auto sample : samples) {
        block_.push_back(sample);
        if (block_.size() == kBlock) {
            Block(done);
            block_.clear();
        }
    }
    ready_.insert(ready_.end(), done.begin(), done.end());
    if (ready_.empty()) {
        return std::nullopt;
    }
    auto phrase = std::move(ready_.front());
    ready_.pop_front();
    return phrase;
}

std::optional<std::vector<std::int16_t>> PhraseDetector::Finish() {
    std::optional<std::vector<std::int16_t>> phrase;
    if (speaking_ && voicedBlocks_ >= kVoicedBlocks) {
        phrase = std::move(phrase_);
    }
    *this = PhraseDetector();
    return phrase;
}

void PhraseDetector::Block(std::vector<std::vector<std::int16_t>>& done) {
    double sum = 0.0;
    for (const auto sample : block_) {
        const double value = sample / 32768.0;
        sum += value * value;
    }
    level_ = std::sqrt(sum / static_cast<double>(kBlock));
    // The room gets quieter at once and louder slowly.
    const bool loud = level_ > std::max(3.0 * noise_, 0.006);
    if (level_ < noise_) {
        noise_ = 0.7 * noise_ + 0.3 * level_;
    } else {
        noise_ += (speaking_ ? 0.0005 : loud ? 0.01 : 0.05) * (level_ - noise_);
    }

    loudBlocks_ = loud ? loudBlocks_ + 1 : 0;
    if (!speaking_) {
        before_.insert(before_.end(), block_.begin(), block_.end());
        while (before_.size() > kBefore) {
            before_.pop_front();
        }
        if (loudBlocks_ >= kStartBlocks) {
            speaking_ = true;
            voicedBlocks_ = loudBlocks_;
            quietBlocks_ = 0;
            phrase_.assign(before_.begin(), before_.end());
            before_.clear();
        }
        return;
    }
    phrase_.insert(phrase_.end(), block_.begin(), block_.end());
    voicedBlocks_ += loud ? 1 : 0;
    quietBlocks_ = loud ? 0 : quietBlocks_ + 1;
    if (quietBlocks_ >= kEndBlocks || phrase_.size() >= kLongest) {
        if (voicedBlocks_ >= kVoicedBlocks) {
            done.push_back(std::move(phrase_));
        }
        phrase_.clear();
        speaking_ = false;
        loudBlocks_ = 0;
    }
}

} // namespace spark3d::services::voice
