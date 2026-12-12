#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "xer_audio_types.h"
#include "xer_effect_chain.h"

#ifdef __ANDROID__
#include <aaudio/AAudio.h>
#endif

namespace XER::AndroidAudio {

// Realtime file player. Decoded input stays in XER float PCM; every output
// callback pulls a block, runs XER::Audio::FX through XerEffectChain, and
// writes processed float PCM into AAudio.
class XerAudioPlayer {
public:
    XerAudioPlayer();
    ~XerAudioPlayer();

    bool Load(const std::string& path, std::string* error);
    bool Start(std::string* error);
    void Stop();

    bool IsLoaded() const;
    bool IsPlaying() const;
    std::string Describe() const;

    bool SetEffectEnabled(const std::string& effect, bool enabled);
    bool SetEffectParameter(const std::string& effect, const std::string& parameter, float value);

private:
#ifdef __ANDROID__
    static aaudio_data_callback_result_t DataCallback(
        AAudioStream* stream, void* user_data, void* audio_data, int32_t frame_count);
    aaudio_data_callback_result_t RenderCallback(void* audio_data, int32_t frame_count);
#endif

    AudioBuffer audio_;
    XerEffectChain effects_;
    std::atomic<size_t> position_{0};
    std::atomic<bool> playing_{false};
    std::atomic<int> output_channels_{0};
    mutable std::mutex mutex_;

#ifdef __ANDROID__
    AAudioStream* stream_ = nullptr;
#endif
};

}  // namespace XER::AndroidAudio
