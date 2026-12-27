#include "media/audio/wasapi_output_stream.h"

#include <cstring>
#include <algorithm>
#include <chrono>

#include "audio/audio_core/audio_engine.h"

namespace XER::Media {

WasapiOutputStream::WasapiOutputStream(const AudioParameters& params)
    : params_(params) {}

WasapiOutputStream::~WasapiOutputStream() { Stop(); }

bool WasapiOutputStream::Open(const AudioParameters& params,
                              std::string* error_out) {
    Stop();
    params_ = params;
    if (!params_.IsValid()) {
        if (error_out) *error_out = "invalid audio parameters";
        return false;
    }
    engine_ = std::make_unique<XER::Audio::Core::AudioEngine>();
    if (!engine_->Initialize(params_.sample_rate,
                             params_.frames_per_buffer,
                             params_.channels())) {
        if (error_out) *error_out = "audio engine init failed";
        engine_.reset();
        return false;
    }
    out_planes_.resize(params_.channels());
    for (auto& p : out_planes_) p.assign(params_.frames_per_buffer, 0.0f);
    out_ptrs_.resize(params_.channels());
    for (int c = 0; c < params_.channels(); ++c)
        out_ptrs_[c] = out_planes_[c].data();
    scratch_.resize(size_t(params_.frames_per_buffer) * params_.channels() * sizeof(float));

    engine_->SetProcessCallback(
        [this](float**, float** outputs, int channels, size_t frames) {
            const auto start = std::chrono::steady_clock::now();
            if (frames > size_t(params_.frames_per_buffer) || channels != params_.channels()) {
                for (int c = 0; c < channels; ++c) std::fill_n(outputs[c], frames, 0.0f);
                ++underruns_;
                return;
            }
            const int n = static_cast<int>(frames);
            const double volume = volume_.load(std::memory_order_relaxed);
            int got = 0;
            if (playing_ && source_ && params_.format == SampleFormat::kF32) {
                got = std::clamp(source_->OnMoreData(scratch_.data(), n, params_), 0, n);
                if (got < n) ++underruns_;
            }
            if (got < n)
                std::memset(scratch_.data() + size_t(got) * channels * sizeof(float),
                            0, size_t(n-got) * channels * sizeof(float));
            const auto* inter =
                reinterpret_cast<const float*>(scratch_.data());
            for (int c = 0; c < channels; ++c)
                for (int f = 0; f < n; ++f)
                    outputs[c][f] = static_cast<float>(
                        inter[f * channels + c] * volume);
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count();
            const auto index = callbacks_.load(std::memory_order_relaxed);
            durations_[index % durations_.size()].store(us, std::memory_order_relaxed);
            callbacks_.store(index + 1, std::memory_order_release);
        });
    return true;
}

void WasapiOutputStream::Start(AudioSourceCallback* source) {
    Stop();
    source_ = source;
    playing_ = true;
    if (!engine_) return;
    engine_->Start();
    const std::uint32_t period_us =
        static_cast<std::uint32_t>(params_.frames_per_buffer) *
        1000000u / static_cast<std::uint32_t>(params_.sample_rate);
    // Device thread: drives the engine each buffer period (the real
    // WASAPI pump replaces this clock when the engine bridge exposes
    // a hardware callback).
    device_thread_.Start(
        [this] {
            if (playing_ && engine_)
                engine_->ProcessAudio(nullptr, out_ptrs_.data(),
                                      params_.frames_per_buffer);
        },
        period_us);
}

void WasapiOutputStream::Stop() {
    playing_ = false;
    device_thread_.Stop();
    if (engine_) engine_->Stop();
}

void WasapiOutputStream::SetVolume(double volume) {
    volume_ = volume < 0.0 ? 0.0 : (volume > 1.0 ? 1.0 : volume);
}

void WasapiOutputStream::Close() { Stop(); }

std::vector<float> WasapiOutputStream::OutputLevels() const {
    return engine_ ? engine_->GetOutputLevels() : std::vector<float>{};
}

WasapiOutputStream::Timing WasapiOutputStream::GetTiming() const {
    const auto total = callbacks_.load(std::memory_order_acquire);
    std::array<std::uint64_t, 512> samples{};
    const auto n = std::min<std::uint64_t>(total, samples.size());
    for (size_t i = 0; i < n; ++i) samples[i] = durations_[i].load(std::memory_order_relaxed);
    std::sort(samples.begin(), samples.begin() + n);
    return {total, underruns_.load(), n ? samples[(99*n - 1)/100] : 0};
}

}  // namespace XER::Media
