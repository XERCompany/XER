/**
 * This file is part of XER, Audio subsystem.
 * Copyright (C) 2026 Yoshi A.
 */
#pragma once

#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace XER {
namespace Audio {
namespace Core {

class AudioAsyncManager {
public:
    static AudioAsyncManager& Instance();

    // Enqueue an audio operation to the thread pool
    void EnqueueAudioOperation(std::function<void()> operation);

    // Pass-through, interleaved samples. Input is copied before enqueue;
    // the caller keeps output alive through future completion.
    std::future<void> ProcessAudioAsync(const float* input, float* output,
                                        size_t frames, int channels);
    // Legacy mono overload.
    std::future<void> ProcessAudioAsync(float* input, float* output, size_t frames);

    // Async file loading
    struct AudioSourceBuffer {
        std::vector<float> data;
        int sample_rate;
        int channels;
        size_t frame_count;
    };
    std::future<AudioSourceBuffer> LoadAudioFileAsync(const std::string& path);

    // Mono analysis returns linear peak and RMS, in that order.
    struct AnalysisResult {
        std::vector<float> data;
        std::string metadata;
    };
    std::future<AnalysisResult> AnalyzeAudioAsync(const float* audio, size_t frames);

    // Async effect processing
    // Legacy overload uses mono, 48 kHz. The input is copied on submission.
    // Keep output (frames * channels floats) alive until the future is ready.
    std::future<void> ProcessEffectAsync(const std::string& effect_name,
                                         float* input, float* output,
                                         size_t frames);

    std::future<void> ProcessEffectAsync(const std::string& effect_name,
                                         const float* input, float* output,
                                         size_t frames, int channels, int sample_rate);

    // Thread pool control
    void Start();
    void Stop();
    bool IsRunning() const;

    // Statistics
    size_t GetPendingOperationCount() const;

private:
    AudioAsyncManager();
    ~AudioAsyncManager();

    AudioAsyncManager(const AudioAsyncManager&) = delete;
    AudioAsyncManager& operator=(const AudioAsyncManager&) = delete;

    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace Core
}  // namespace Audio
}  // namespace XER