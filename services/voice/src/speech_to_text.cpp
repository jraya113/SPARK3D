#include "spark3d/services/voice/speech_to_text.hpp"

#include <algorithm>
#include <mutex>
#include <system_error>
#include <thread>

#ifdef SPARK3D_HAS_WHISPER
#include <whisper.h>
#if defined(_MSC_VER) && defined(_M_X64)
#include <immintrin.h>
#include <intrin.h>
#endif
#endif

namespace spark3d::services::voice {

namespace {

#ifdef SPARK3D_HAS_WHISPER
/// whisper.cpp is built for processors with AVX2 (made since 2013), without which it is about ten
/// times slower. See cmake/vcpkg-overlays/ports/ggml.
bool ProcessorIsNewEnough() {
#if defined(_MSC_VER) && defined(_M_X64)
    int id[4]{};
    __cpuid(id, 1);
    const bool avx = (id[2] & (1 << 27)) != 0 && (id[2] & (1 << 12)) != 0 && (_xgetbv(0) & 6) == 6;
    __cpuidex(id, 7, 0);
    return avx && (id[1] & (1 << 5)) != 0;
#elif defined(__x86_64__)
    return __builtin_cpu_supports("avx2") != 0 && __builtin_cpu_supports("fma") != 0;
#else
    return true;
#endif
}
#endif

} // namespace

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
    res.error = "WisprFlowProvider: not implemented yet; use WhisperCppProvider";
    return res;
}

/// Holds the loaded model, which takes seconds to read, for the lifetime of the provider.
struct WhisperCppProvider::Impl {
#ifdef SPARK3D_HAS_WHISPER
    std::mutex mutex; // A whisper context can only be used by one thread at a time.
    whisper_context* context = nullptr;

    ~Impl() {
        if (context) {
            whisper_free(context);
        }
    }
#endif
};

WhisperCppProvider::WhisperCppProvider(std::filesystem::path modelPath, std::string hint)
    : modelPath_(std::move(modelPath)),
      hint_(std::move(hint)),
      impl_(std::make_unique<Impl>()) {}

WhisperCppProvider::~WhisperCppProvider() = default;

bool WhisperCppProvider::IsAvailable() const {
#ifdef SPARK3D_HAS_WHISPER
    std::error_code ec;
    return ProcessorIsNewEnough() && std::filesystem::is_regular_file(modelPath_, ec);
#else
    return false;
#endif
}

SttResult WhisperCppProvider::Transcribe(const std::vector<std::int16_t>& pcm16kMono) {
    SttResult res;
    res.provider = Name();
    if (pcm16kMono.empty()) {
        res.error = "WhisperCppProvider: empty PCM audio buffer";
        return res;
    }
    std::error_code ec;
    const auto utf8 = modelPath_.u8string();
    const std::string path(utf8.begin(), utf8.end()); // whisper.cpp takes UTF-8 on every system
    if (!std::filesystem::is_regular_file(modelPath_, ec)) {
        res.error = "WhisperCppProvider: local Whisper model file not found: '" + path + "'";
        return res;
    }
#ifdef SPARK3D_HAS_WHISPER
    if (!ProcessorIsNewEnough()) {
        res.error = "WhisperCppProvider: this processor is too old for speech recognition";
        return res;
    }
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->context) {
        impl_->context = whisper_init_from_file_with_params(
            path.c_str(), whisper_context_default_params());
    }
    whisper_context* const ctx = impl_->context;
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
    wparams.n_threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1U, 8U));
    wparams.no_context = true; // Each phrase stands alone
    wparams.no_timestamps = true;
    wparams.single_segment = true;
    wparams.suppress_blank = true;
    wparams.initial_prompt = hint_.empty() ? nullptr : hint_.c_str();
    // Whisper always works through 30 s of sound (1500 steps). A short phrase needs only a part of
    // that, which makes the answer come twice as fast. With less than 768 it starts to repeat itself.
    const int needed = static_cast<int>(floatPcm.size() / 320) + 128;
    wparams.audio_ctx = needed < 1200 ? std::max(needed, 768) : 0;
    wparams.temperature_inc = 0.0F; // Do not guess again and again when a word is unclear
    wparams.max_tokens = 100;

    const int rc = whisper_full(ctx, wparams, floatPcm.data(), static_cast<int>(floatPcm.size()));
    if (rc != 0) {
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
    // It writes sounds that are not speech as "[BLANK_AUDIO]" or "(clicking)".
    for (const auto& [open, close] : {std::pair{'[', ']'}, std::pair{'(', ')'}}) {
        for (auto start = res.text.find(open); start != std::string::npos; start = res.text.find(open)) {
            const auto end = res.text.find(close, start);
            res.text.erase(start, end == std::string::npos ? end : end - start + 1);
        }
    }
    const auto first = res.text.find_first_not_of(' ');
    res.text.erase(0, first);
    res.ok = true;
#else
    res.error = "WhisperCppProvider: whisper.cpp not linked in this build";
#endif
    return res;
}

} // namespace spark3d::services::voice
