#pragma once

#include "spark3d/services/voice/audio.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

class QAudioSource;
class QIODevice;
class QThread;

namespace spark3d::ui::desktop {

/// Listens to the microphone and gives what was said as text. The sound stays on this computer.
/// The recognizer runs in a thread of its own, so the program does not wait for it.
class VoiceListener final : public QObject {
    Q_OBJECT

public:
    VoiceListener(std::filesystem::path model, QObject* parent);
    ~VoiceListener() override;

    /// Returns why the microphone cannot be used, or an empty text.
    [[nodiscard]] QString Start();
    void Stop();
    [[nodiscard]] bool IsListening() const { return source_ != nullptr; }
    [[nodiscard]] int Round() const { return round_; }
    /// Takes sound as a microphone gives it. Start connects the microphone to this.
    void Add(const std::vector<std::int16_t>& samples);

signals:
    /// Loudness from 0 to 1.
    void Level(double level, bool speaking);
    /// A phrase ended, and its words come soon.
    void Thinking();
    /// `round` counts the calls of Start, so words that come late still go to who asked for them.
    void Heard(const QString& text, int round);
    void Failed(const QString& error, int round);

private:
    void Recognize(std::vector<std::int16_t> phrase);

    std::unique_ptr<QThread> thread_;
    QObject* worker_ = nullptr; // Lives in the thread
    std::unique_ptr<QAudioSource> source_;
    QIODevice* sound_ = nullptr;
    std::optional<services::voice::AudioConverter> converter_;
    services::voice::PhraseDetector detector_;
    int round_ = 0;
};

} // namespace spark3d::ui::desktop
