/**
 * This file is part of XER, Audio subsystem.
 * Copyright (C) 2026 Yoshi A.
 */
#include "audio/audio_core/audio_async_manager.h"

#include "async_io/io_thread_pool.h"
#include "audio/audio_core/audio_source_loader.h"
#include "audio/fx_customs/fx_customs_presets.h"
#include "helper/path_utils.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XER {
namespace Audio {
namespace Core {

class AudioAsyncManager::Impl {
public:
    // Stop must drain only audio jobs, never the process-wide I/O pool.
    XER::AsyncIO::IO::Async::IOThreadPool thread_pool_{2};
};

AudioAsyncManager::AudioAsyncManager() : impl_(std::make_unique<Impl>()) {}

AudioAsyncManager::~AudioAsyncManager() = default;

AudioAsyncManager& AudioAsyncManager::Instance() {
    static AudioAsyncManager instance;
    return instance;
}

void AudioAsyncManager::EnqueueAudioOperation(std::function<void()> operation) {
    impl_->thread_pool_.Enqueue(std::move(operation));
}

std::future<void> AudioAsyncManager::ProcessAudioAsync(float* input, float* output, size_t frames) {
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();

    EnqueueAudioOperation([promise, input, output, frames]() {
        // TODO: Implement actual audio processing
        // For now, just copy input to output
        if (input && output) {
            std::copy(input, input + frames, output);
        }
        promise->set_value();
    });

    return future;
}

std::future<AudioAsyncManager::AudioSourceBuffer>
AudioAsyncManager::LoadAudioFileAsync(const std::string& path) {
    std::packaged_task<AudioSourceBuffer()> task([path] {
        AudioSourceLoadOptions options;
        options.input_path = XER::Helper::Path::FromUtf8(path);
        options.target_sample_rate = 0;
        options.target_channels = 0;
        XER::Audio::Core::AudioSourceBuffer decoded;
        std::string error;
        if (!AudioSourceLoader::Load(options, &decoded, &error)) {
            throw std::runtime_error(error.empty() ? "Audio decoding failed" : error);
        }
        return AudioSourceBuffer{std::move(decoded.samples), decoded.sample_rate,
                                 decoded.channels, decoded.frame_count};
    });
    auto future = task.get_future();
    impl_->thread_pool_.Enqueue(std::move(task));
    return future;
}

std::future<AudioAsyncManager::AnalysisResult>
AudioAsyncManager::AnalyzeAudioAsync(const float* audio, size_t frames) {
    auto promise = std::make_shared<std::promise<AnalysisResult>>();
    auto future = promise->get_future();

    EnqueueAudioOperation([promise, audio, frames]() {
        // TODO: Implement actual analysis
        AnalysisResult result;
        promise->set_value(result);
    });

    return future;
}

std::future<void> AudioAsyncManager::ProcessEffectAsync(const std::string& effect_name,
                                                         float* input, float* output,
                                                         size_t frames) {
    return ProcessEffectAsync(effect_name, input, output, frames, 1, 48000);
}

std::future<void> AudioAsyncManager::ProcessEffectAsync(
    const std::string& effect_name, const float* input, float* output,
    size_t frames, int channels, int sample_rate) {
    if (!input || !output || frames == 0 || channels <= 0 || sample_rate <= 0 ||
        frames > std::vector<float>().max_size() / static_cast<size_t>(channels)) {
        throw std::invalid_argument("Invalid effect buffer or audio format");
    }
    std::vector<float> samples(input, input + frames * static_cast<size_t>(channels));
    std::packaged_task<void()> task([effect_name, samples = std::move(samples),
                                     output, channels, sample_rate] {
        if (!FX::Customs::IsFxCustomPresetSupported(effect_name)) {
            throw std::invalid_argument("Unknown effect: " + effect_name);
        }
        std::vector<float> result;
        std::string error;
        FX::CustomEffectReport report;
        if (!FX::Customs::RenderFxCustomPresetInterleaved(
                effect_name, static_cast<float>(sample_rate), samples, channels,
                &result, &report, "builtin://gain", &error) ||
            result.size() != samples.size()) {
            throw std::runtime_error(error.empty() ? "Unexpected effect output" : error);
        }
        std::copy(result.begin(), result.end(), output);
    });
    auto future = task.get_future();
    impl_->thread_pool_.Enqueue(std::move(task));
    return future;
}

void AudioAsyncManager::Start() {
    if (!impl_->thread_pool_.IsRunning()) {
        impl_->thread_pool_.Start();
    }
}

void AudioAsyncManager::Stop() {
    if (impl_->thread_pool_.IsRunning()) {
        impl_->thread_pool_.Stop();
    }
}

bool AudioAsyncManager::IsRunning() const {
    return impl_->thread_pool_.IsRunning();
}

size_t AudioAsyncManager::GetPendingOperationCount() const {
    return impl_->thread_pool_.GetPendingTaskCount();
}

}  // namespace Core
}  // namespace Audio
}  // namespace XER