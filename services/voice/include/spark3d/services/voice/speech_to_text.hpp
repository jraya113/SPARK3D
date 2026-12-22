#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::services::voice {

struct SttResult {
    bool ok = false;
    std::string text;
    std::string provider;
    std::string error;
};

/// Abstract speech-to-text interface for 16 kHz mono 16-bit PCM audio.
class ISpeechToTextProvider {
public:
    virtual ~ISpeechToTextProvider() = default;
    [[nodiscard]] virtual std::string Name() const = 0;
    /// False when the provider cannot work in this build or setup. Do not offer it to users then.
    [[nodiscard]] virtual bool IsAvailable() const = 0;
    [[nodiscard]] virtual SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) = 0;
};

/// Placeholder for the Wispr Flow cloud API. Streaming is not implemented: IsAvailable() is
/// false and Transcribe() always fails. It only holds the settings and the CAD vocabulary
/// (fillet, chamfer, B-Rep, etc.) that a real client will need.
class WisprFlowProvider final : public ISpeechToTextProvider {
public:
    explicit WisprFlowProvider(
        std::string apiKey = {},
        std::string wsEndpoint = "wss://api.wisprflow.ai/v1/stream");

    [[nodiscard]] std::string Name() const override { return "WisprFlow"; }
    [[nodiscard]] bool IsAvailable() const override { return false; }
    [[nodiscard]] SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) override;

    [[nodiscard]] const std::vector<std::string>& Vocabulary() const noexcept { return vocab_; }
    void SetVocabulary(std::vector<std::string> vocab) { vocab_ = std::move(vocab); }

    /// Default CAD/CAE engineering vocabulary dictionary for a future streaming client.
    [[nodiscard]] static std::vector<std::string> DefaultCadVocabulary();

private:
    std::string apiKey_;
    std::string wsEndpoint_;
    std::vector<std::string> vocab_;
};

/// Local offline STT adapter backed by whisper.cpp (linked via vcpkg). The model is loaded on
/// first use and kept, so later phrases do not wait for it.
class WhisperCppProvider final : public ISpeechToTextProvider {
public:
    explicit WhisperCppProvider(std::string modelPath = {});
    ~WhisperCppProvider() override;

    WhisperCppProvider(const WhisperCppProvider&) = delete;
    WhisperCppProvider& operator=(const WhisperCppProvider&) = delete;

    [[nodiscard]] std::string Name() const override { return "whisper.cpp"; }
    /// True when whisper.cpp is linked and the model file exists.
    [[nodiscard]] bool IsAvailable() const override;
    [[nodiscard]] SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) override;

private:
    struct Impl;

    std::string modelPath_;
    std::unique_ptr<Impl> impl_;
};

/// Push-to-talk audio recorder configured for 16 kHz mono 16-bit signed PCM.
/// Uses Qt6::Multimedia QAudioSource when built with SPARK3D_HAS_QT_MULTIMEDIA.
class PushToTalkCapture {
public:
    static constexpr int kSampleRateHz = 16000;
    static constexpr int kChannels = 1;

    PushToTalkCapture();
    ~PushToTalkCapture();

    PushToTalkCapture(const PushToTalkCapture&) = delete;
    PushToTalkCapture& operator=(const PushToTalkCapture&) = delete;

    [[nodiscard]] bool IsSupported() const noexcept;
    bool Start();
    std::vector<std::int16_t> StopAndDrain();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace spark3d::services::voice
