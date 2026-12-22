#pragma once

#include <cstdint>
#include <filesystem>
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
    /// `hint` is text in the style of what will be said. It teaches the recognizer the words to expect.
    explicit WhisperCppProvider(std::filesystem::path modelPath = {}, std::string hint = {});
    ~WhisperCppProvider() override;

    WhisperCppProvider(const WhisperCppProvider&) = delete;
    WhisperCppProvider& operator=(const WhisperCppProvider&) = delete;

    [[nodiscard]] std::string Name() const override { return "whisper.cpp"; }
    /// True when whisper.cpp is linked and the model file exists.
    [[nodiscard]] bool IsAvailable() const override;
    [[nodiscard]] SttResult Transcribe(const std::vector<std::int16_t>& pcm16kMono) override;

private:
    struct Impl;

    std::filesystem::path modelPath_;
    std::string hint_;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::services::voice
