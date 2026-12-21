#pragma once

#include <cstdint>
#include <functional>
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
    [[nodiscard]] virtual SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) = 0;
};

/// Cloud WebSocket STT adapter targeting the Wispr Flow API with a CAD engineering
/// vocabulary dictionary to improve accuracy on domain terms (fillet, chamfer, B-Rep, etc.).
class WisprFlowProvider final : public ISpeechToTextProvider {
public:
    explicit WisprFlowProvider(
        std::string apiKey = {},
        std::string wsEndpoint = "wss://api.wisprflow.ai/v1/stream");

    [[nodiscard]] std::string Name() const override { return "WisprFlow"; }
    [[nodiscard]] SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) override;

    [[nodiscard]] const std::vector<std::string>& Vocabulary() const noexcept { return vocab_; }
    void SetVocabulary(std::vector<std::string> vocab) { vocab_ = std::move(vocab); }

    /// Default CAD/CAE engineering vocabulary dictionary sent during WebSocket handshake.
    [[nodiscard]] static std::vector<std::string> DefaultCadVocabulary();

private:
    std::string apiKey_;
    std::string wsEndpoint_;
    std::vector<std::string> vocab_;
};

/// Local offline fallback STT adapter backed by whisper.cpp (linked via vcpkg).
class WhisperCppProvider final : public ISpeechToTextProvider {
public:
    explicit WhisperCppProvider(std::string modelPath = {});

    [[nodiscard]] std::string Name() const override { return "whisper.cpp"; }
    [[nodiscard]] SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) override;

private:
    std::string modelPath_;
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
