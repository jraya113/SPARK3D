#include "voice_listener.hpp"

#include "spark3d/services/voice/speech_to_text.hpp"
#include "spark3d/services/voice/spoken_command.hpp"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QMediaDevices>
#include <QThread>

#include <utility>

namespace spark3d::ui::desktop {

using services::voice::AudioConverter;
using services::voice::SampleFormat;

namespace {

/// Owns the recognizer in the worker thread.
class Recognizer final : public QObject {
public:
    explicit Recognizer(std::filesystem::path model) : provider(std::move(model), services::voice::SpeechHint()) {}
    services::voice::WhisperCppProvider provider;
};

SampleFormat FormatOf(QAudioFormat::SampleFormat format) {
    switch (format) {
        case QAudioFormat::UInt8: return SampleFormat::UInt8;
        case QAudioFormat::Int32: return SampleFormat::Int32;
        case QAudioFormat::Float: return SampleFormat::Float;
        default: return SampleFormat::Int16;
    }
}

} // namespace

VoiceListener::VoiceListener(std::filesystem::path model, QObject* parent) : QObject(parent), thread_(std::make_unique<QThread>()) {
    auto* recognizer = new Recognizer(std::move(model));
    worker_ = recognizer;
    recognizer->moveToThread(thread_.get());
    connect(thread_.get(), &QThread::finished, recognizer, &QObject::deleteLater);
    thread_->setObjectName(QStringLiteral("speech"));
    thread_->setStackSize(8 * 1024 * 1024);
    thread_->start();
}

VoiceListener::~VoiceListener() {
    source_.reset();
    thread_->quit();
    thread_->wait();
}

QString VoiceListener::Start() {
    if (source_) {
        return {};
    }
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        return tr("No microphone was found. You can type or dictate into the field below instead.");
    }
    // The format that the microphone likes best always works, and is converted here.
    const QAudioFormat format = device.preferredFormat();
    converter_.emplace(format.sampleRate(), format.channelCount(), FormatOf(format.sampleFormat()));
    detector_ = {};
    ++round_;
    source_ = std::make_unique<QAudioSource>(device, format);
    sound_ = source_->start();
    if (!sound_ || source_->error() != QtAudio::NoError) {
        source_.reset();
        return tr("The microphone could not be opened. Check that this program may use it in the privacy settings of the system.");
    }
    connect(sound_, &QIODevice::readyRead, this, [this]() {
        const QByteArray bytes = sound_->readAll();
        Add(converter_->Convert(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    });
    return {};
}

void VoiceListener::Stop() {
    if (!source_) {
        return;
    }
    source_->stop();
    // This can be called while the sound arrives.
    source_.release()->deleteLater();
    sound_ = nullptr;
    if (auto phrase = detector_.Finish()) {
        Recognize(std::move(*phrase));
    }
    emit Level(0.0, false);
}

void VoiceListener::Add(const std::vector<std::int16_t>& samples) {
    auto phrase = detector_.Add(samples);
    emit Level(detector_.Level(), detector_.IsSpeaking());
    if (phrase) {
        Recognize(std::move(*phrase));
    }
}

void VoiceListener::Recognize(std::vector<std::int16_t> phrase) {
    emit Thinking();
    QMetaObject::invokeMethod(worker_, [this, worker = static_cast<Recognizer*>(worker_), phrase = std::move(phrase), round = round_]() {
        const auto result = worker->provider.Transcribe(phrase);
        // The destructor waits for this thread, so `this` is still there.
        QMetaObject::invokeMethod(this, [this, result, round]() {
            if (result.ok) {
                emit Heard(QString::fromStdString(result.text).trimmed(), round);
            } else {
                emit Failed(QString::fromStdString(result.error), round);
            }
        });
    });
}

} // namespace spark3d::ui::desktop
