#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace spark3d::services::voice {

/// Speech recognition takes 16 kHz mono sound.
inline constexpr int kSpeechRateHz = 16000;

enum class SampleFormat { UInt8, Int16, Int32, Float };

/// Turns the sound of any microphone into 16 kHz mono 16-bit samples, piece by piece.
class AudioConverter {
public:
    AudioConverter(int rateHz, int channels, SampleFormat format);

    [[nodiscard]] std::vector<std::int16_t> Convert(const char* data, std::size_t bytes);

private:
    double step_; // Input samples for each output sample
    std::size_t channels_;
    SampleFormat format_;
    std::vector<char> rest_; // Bytes of an unfinished frame
    double position_ = 0.0;  // Of the next output sample, counted from `previous_`
    double previous_ = 0.0;
    double sum_ = 0.0;
    double weight_ = 0.0;
};

/// Cuts a stream of sound into phrases: speech that is followed by a short silence. Learns how
/// loud the room is, so a fan does not count as speech.
class PhraseDetector {
public:
    /// Adds sound and gives a phrase once the person has stopped speaking.
    [[nodiscard]] std::optional<std::vector<std::int16_t>> Add(const std::vector<std::int16_t>& samples);
    /// Ends the phrase now, for example when the microphone is switched off.
    [[nodiscard]] std::optional<std::vector<std::int16_t>> Finish();

    [[nodiscard]] bool IsSpeaking() const { return speaking_; }
    /// Loudness of the newest sound, from 0 to 1.
    [[nodiscard]] double Level() const { return level_; }

private:
    void Block(std::vector<std::vector<std::int16_t>>& done);

    std::vector<std::int16_t> block_;   // Sound that does not fill a block yet
    std::deque<std::int16_t> before_;   // Sound just before speech, so that the first letter is kept
    std::vector<std::int16_t> phrase_;
    std::deque<std::vector<std::int16_t>> ready_;
    double noise_ = 0.003;
    double level_ = 0.0;
    int loudBlocks_ = 0;
    int voicedBlocks_ = 0;
    int quietBlocks_ = 0;
    bool speaking_ = false;
};

} // namespace spark3d::services::voice
