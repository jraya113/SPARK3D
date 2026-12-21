#include "spark3d/services/voice/speech_to_text.hpp"

#include <filesystem>

#ifdef SPARK3D_HAS_WHISPER
#include <whisper.h>
#endif

#ifdef SPARK3D_HAS_QT_MULTIMEDIA
#include <QAudioFormat>
#include <QAudioSource>
#include <QBuffer>
#include <QMediaDevices>
#endif

namespace spark3d::services::voice {

std::vector<std::string> WisprFlowProvider::DefaultCadVocabulary() {
    return {
        "extrude", "revolve", "loft", "sweep", "fillet", "chamfer",
        "boolean", "fuse", "cut", "intersect", "push pull", "hollow",
        "sketch", "coincident", "parallel", "perpendicular", "tangent",
        "B-Rep", "OCAF", "STEP", "IGES", "3MF", "glTF", "DXF",
        "Gmsh", "CalculiX", "OpenFOAM", "von Mises", "isometric",
        "wireframe", "shaded", "MBOM", "BOP", "torque", "millimeters",
    };
}

WisprFlowProvider::WisprFlowProvider(std::string apiKey, std::string wsEndpoint)
    : apiKey_(std::move(apiKey)),
      wsEndpoint_(std::move(wsEndpoint)),
      vocab_(DefaultCadVocabulary()) {}

SttResult WisprFlowProvider::Transcribe(const std::vector<std::int16_t>& pcm16kMono) {
    SttResult res;
    res.provider = Name();
    if (pcm16kMono.empty()) {
        res.error = "WisprFlowProvider: empty PCM audio buffer";
        return res;
    }
    if (apiKey_.empty()) {
        res.error = "WisprFlowProvider: missing API key (store in SecretStore / QtKeychain)";
        return res;
    }
#ifdef SPARK3D_HAS_QT_WEBSOCKETS
    res.error = "WisprFlowProvider: live WebSocket streaming requires active event loop connection to " +
                wsEndpoint_;
#else
    res.error = "WisprFlowProvider: Qt6::WebSockets not linked in this build (falling back to whisper.cpp)";
#endif
    return res;
}

WhisperCppProvider::WhisperCppProvider(std::string modelPath)
    : modelPath_(std::move(modelPath)) {}

SttResult WhisperCppProvider::Transcribe(const std::vector<std::int16_t>& pcm16kMono) {
    SttResult res;
    res.provider = Name();
    if (pcm16kMono.empty()) {
        res.error = "WhisperCppProvider: empty PCM audio buffer";
        return res;
    }
    if (modelPath_.empty() || !std::filesystem::exists(modelPath_)) {
        res.error = "WhisperCppProvider: local Whisper model file not found: '" + modelPath_ + "'";
        return res;
    }
#ifdef SPARK3D_HAS_WHISPER
    whisper_context_params cparams = whisper_context_default_params();
    whisper_context* ctx = whisper_init_from_file_with_params(modelPath_.c_str(), cparams);
    if (!ctx) {
        res.error = "WhisperCppProvider: whisper_init_from_file_with_params failed";
        return res;
    }

    std::vector<float> floatPcm(pcm16kMono.size());
    for (std::size_t i = 0; i < pcm16kMono.size(); ++i) {
        floatPcm[i] = static_cast<float>(pcm16kMono[i]) / 32768.0f;
    }

    whisper_full_params wparams = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    wparams.print_progress = false;
    wparams.print_realtime = false;
    wparams.print_timestamps = false;
    wparams.language = "en";

    const int rc = whisper_full(ctx, wparams, floatPcm.data(), static_cast<int>(floatPcm.size()));
    if (rc != 0) {
        whisper_free(ctx);
        res.error = "WhisperCppProvider: whisper_full failed with code " + std::to_string(rc);
        return res;
    }

    const int nSeg = whisper_full_n_segments(ctx);
    for (int i = 0; i < nSeg; ++i) {
        const char* seg = whisper_full_get_segment_text(ctx, i);
        if (seg) {
            res.text += seg;
        }
    }
    whisper_free(ctx);
    res.ok = true;
#else
    res.error = "WhisperCppProvider: whisper.cpp not linked in this build";
#endif
    return res;
}

struct PushToTalkCapture::Impl {
#ifdef SPARK3D_HAS_QT_MULTIMEDIA
    QAudioSource* source = nullptr;
    QBuffer buffer;
    bool recording = false;
#endif
};

PushToTalkCapture::PushToTalkCapture()
    : impl_(new Impl()) {}

PushToTalkCapture::~PushToTalkCapture() {
#ifdef SPARK3D_HAS_QT_MULTIMEDIA
    if (impl_->source) {
        impl_->source->stop();
        delete impl_->source;
    }
#endif
    delete impl_;
}

bool PushToTalkCapture::IsSupported() const noexcept {
#ifdef SPARK3D_HAS_QT_MULTIMEDIA
    return !QMediaDevices::defaultAudioInput().isNull();
#else
    return false;
#endif
}

bool PushToTalkCapture::Start() {
#ifdef SPARK3D_HAS_QT_MULTIMEDIA
    QAudioFormat fmt;
    fmt.setSampleRate(kSampleRateHz);
    fmt.setChannelCount(kChannels);
    fmt.setSampleFormat(QAudioFormat::Int16);

    const auto device = QMediaDevices::defaultAudioInput();
    if (device.isNull() || !device.isFormatSupported(fmt)) {
        return false;
    }
    delete impl_->source;
    impl_->source = new QAudioSource(device, fmt);
    impl_->buffer.setData(QByteArray{});
    impl_->buffer.open(QIODevice::WriteOnly | QIODevice::Truncate);
    impl_->source->start(&impl_->buffer);
    impl_->recording = true;
    return true;
#else
    return false;
#endif
}

std::vector<std::int16_t> PushToTalkCapture::StopAndDrain() {
    std::vector<std::int16_t> pcm;
#ifdef SPARK3D_HAS_QT_MULTIMEDIA
    if (!impl_->recording || !impl_->source) {
        return pcm;
    }
    impl_->source->stop();
    impl_->buffer.close();
    impl_->recording = false;

    const QByteArray& bytes = impl_->buffer.data();
    const std::size_t count = static_cast<std::size_t>(bytes.size()) / sizeof(std::int16_t);
    pcm.resize(count);
    std::memcpy(pcm.data(), bytes.constData(), count * sizeof(std::int16_t));
#endif
    return pcm;
}

} // namespace spark3d::services::voice
