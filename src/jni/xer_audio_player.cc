#include "xer_audio_player.h"

#include <algorithm>
#include <cstring>
#include <sstream>

#include "xer_audio_file.h"

namespace XER::AndroidAudio {
namespace {

void SetError(std::string* error, const std::string& value) {
    if (error != nullptr) *error = value;
}

}  // namespace

XerAudioPlayer::XerAudioPlayer() = default;

XerAudioPlayer::~XerAudioPlayer() {
    Stop();
}

bool XerAudioPlayer::Load(const std::string& path, std::string* error) {
    Stop();
    AudioBuffer decoded;
    if (!LoadAudioFile(path, &decoded, error)) {
        return false;
    }
    if (!effects_.Prepare(decoded.sample_rate, decoded.channels)) {
        SetError(error, "failed to initialize XER realtime effect chain");
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        audio_ = std::move(decoded);
        position_.store(0);
    }
    return true;
}

#ifdef __ANDROID__
aaudio_data_callback_result_t XerAudioPlayer::DataCallback(
        AAudioStream* stream, void* user_data, void* audio_data, int32_t frame_count) {
    (void)stream;
    auto* player = static_cast<XerAudioPlayer*>(user_data);
    if (player == nullptr) {
        return AAUDIO_CALLBACK_RESULT_STOP;
    }
    return player->RenderCallback(audio_data, frame_count);
}

aaudio_data_callback_result_t XerAudioPlayer::RenderCallback(void* audio_data, int32_t frame_count) {
    float* output = static_cast<float*>(audio_data);
    if (output == nullptr || frame_count <= 0) {
        return AAUDIO_CALLBACK_RESULT_STOP;
    }

    const int output_channels = output_channels_.load();
    if (output_channels <= 0 || audio_.samples.empty()) {
        std::memset(output, 0, static_cast<size_t>(frame_count) * sizeof(float));
        return AAUDIO_CALLBACK_RESULT_STOP;
    }

    std::vector<float> block(static_cast<size_t>(frame_count) * static_cast<size_t>(output_channels), 0.0f);
    const size_t total_frames = audio_.FrameCount();
    const int input_channels = std::max(1, audio_.channels);
    size_t position = position_.load();

    const bool looping = looping_.load();
    bool reached_end = false;
    for (int32_t frame = 0; frame < frame_count; ++frame) {
        size_t source_frame = 0;
        if (total_frames != 0) {
            if (position >= total_frames) {
                if (!looping) {
                    reached_end = true;
                    break;
                }
                position = position % total_frames;
            }
            source_frame = position;
        }
        for (int channel = 0; channel < output_channels; ++channel) {
            const int source_channel = std::min(channel, input_channels - 1);
            block[static_cast<size_t>(frame) * static_cast<size_t>(output_channels) + static_cast<size_t>(channel)] =
                total_frames == 0 ? 0.0f :
                audio_.samples[source_frame * static_cast<size_t>(input_channels) + static_cast<size_t>(source_channel)];
        }
        ++position;
    }
    if (!looping && position >= total_frames) {
        reached_end = true;
    }
    if (reached_end) {
        // Pin the playhead at the end: the UI reads a stable
        // position == duration instead of a wrapped zero.
        position_.store(total_frames);
        playing_.store(false);
    } else {
        position_.store(total_frames == 0 ? 0 : position % total_frames);
    }

    effects_.ProcessInterleaved(block.data(), static_cast<size_t>(frame_count));
    const float volume = volume_.load();
    if (volume != 1.0f) {
        for (float& sample : block) sample *= volume;
    }
    std::copy(block.begin(), block.end(), output);
    // Keep the stream alive while Pause() is being negotiated. Returning STOP
    // merely because playing_ is false can make a paused stream impossible to
    // resume; stream lifetime itself is controlled by requestStop/close.
    return reached_end ? AAUDIO_CALLBACK_RESULT_STOP : AAUDIO_CALLBACK_RESULT_CONTINUE;
}
#endif

bool XerAudioPlayer::Start(std::string* error) {
#ifndef __ANDROID__
    SetError(error, "AAudio output is available only on Android");
    return false;
#else
    std::lock_guard lock(mutex_);
    if (audio_.samples.empty()) {
        SetError(error, "no audio file loaded");
        return false;
    }
    if (stream_ != nullptr) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || builder == nullptr) {
        SetError(error, "AAudio_createStreamBuilder failed");
        return false;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setSampleRate(builder, audio_.sample_rate);
    AAudioStreamBuilder_setChannelCount(builder, audio_.channels);
    AAudioStreamBuilder_setDataCallback(builder, &XerAudioPlayer::DataCallback, this);

    const aaudio_result_t open_result = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    if (open_result != AAUDIO_OK || stream_ == nullptr) {
        SetError(error, std::string("AAudio open failed: ") + AAudio_convertResultToText(open_result));
        return false;
    }
    if (AAudioStream_getFormat(stream_) != AAUDIO_FORMAT_PCM_FLOAT ||
        AAudioStream_getSampleRate(stream_) != audio_.sample_rate ||
        AAudioStream_getChannelCount(stream_) != audio_.channels) {
        const int rate = AAudioStream_getSampleRate(stream_);
        const int channels = AAudioStream_getChannelCount(stream_);
        std::ostringstream details;
        details << "AAudio negotiated unsupported format (rate=" << rate
                << ", channels=" << channels << ")";
        AAudioStream_close(stream_);
        stream_ = nullptr;
        SetError(error, details.str());
        return false;
    }

    output_channels_.store(AAudioStream_getChannelCount(stream_));
    playing_.store(true);
    const aaudio_result_t start_result = AAudioStream_requestStart(stream_);
    if (start_result != AAUDIO_OK) {
        playing_.store(false);
        output_channels_.store(0);
        SetError(error, std::string("AAudio start failed: ") + AAudio_convertResultToText(start_result));
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    return true;
#endif
}

void XerAudioPlayer::Stop() {
    playing_.store(false);
#ifdef __ANDROID__
    std::lock_guard lock(mutex_);
    if (stream_ != nullptr) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
        output_channels_.store(0);
    }
#endif
}

bool XerAudioPlayer::IsLoaded() const {
    std::lock_guard lock(mutex_);
    return !audio_.samples.empty();
}

bool XerAudioPlayer::IsPlaying() const {
    return playing_.load();
}

std::string XerAudioPlayer::Describe() const {
    std::lock_guard lock(mutex_);
    std::ostringstream out;
    out << "loaded=" << (!audio_.samples.empty())
        << " playing=" << playing_.load()
        << " rate=" << audio_.sample_rate
        << " channels=" << audio_.channels
        << " frames=" << audio_.FrameCount()
        << " position=" << position_.load();
    return out.str();
}

bool XerAudioPlayer::Seek(double seconds) {
    std::lock_guard lock(mutex_);
    if (audio_.samples.empty() || audio_.sample_rate <= 0) return false;
    const double clamped = std::clamp(seconds, 0.0, DurationSeconds());
    position_.store(static_cast<size_t>(clamped * audio_.sample_rate));
    return true;
}

double XerAudioPlayer::PositionSeconds() const {
    if (audio_.sample_rate <= 0) return 0.0;
    return static_cast<double>(position_.load()) / audio_.sample_rate;
}

double XerAudioPlayer::DurationSeconds() const {
    if (audio_.sample_rate <= 0) return 0.0;
    return static_cast<double>(audio_.FrameCount()) / audio_.sample_rate;
}

void XerAudioPlayer::SetVolume(float volume) {
    volume_.store(std::clamp(volume, 0.0f, 1.0f));
}

bool XerAudioPlayer::Pause() {
    if (!playing_.load()) return false;
    playing_.store(false);
#ifdef __ANDROID__
    std::lock_guard lock(mutex_);
    if (stream_ != nullptr) {
        AAudioStream_requestPause(stream_);
    }
#endif
    return true;
}

bool XerAudioPlayer::Resume(std::string* error) {
#ifndef __ANDROID__
    SetError(error, "AAudio output is available only on Android");
    return false;
#else
    if (stream_ == nullptr || audio_.samples.empty()) {
        return Start(error);
    }
    playing_.store(true);
    const aaudio_result_t result = AAudioStream_requestStart(stream_);
    if (result != AAUDIO_OK) {
        playing_.store(false);
        SetError(error, std::string("AAudio resume failed: ") + AAudio_convertResultToText(result));
        return false;
    }
    return true;
#endif
}

bool XerAudioPlayer::SetEffectEnabled(const std::string& effect, bool enabled) {
    return effects_.SetEffectEnabled(effect, enabled);
}

bool XerAudioPlayer::SetEffectParameter(const std::string& effect, const std::string& parameter, float value) {
    return effects_.SetEffectParameter(effect, parameter, value);
}

}  // namespace XER::AndroidAudio
