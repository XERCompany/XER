#include "audio_edit/audio_io.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <utility>

#include "audio_edit/audio_dsp.h"
#include "cache/cache_utils.h"
#include "helper/path_utils.h"
#include "helper/string_utils.h"
#include "media_decoder.h"
#include "playback/audio_output.h"
#include "playback/audio_sink_factory.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"

#ifdef _WIN32
#include "cable_wasapi.h"
#endif

namespace XER::VideoEditor::AudioEdit {
namespace {

using XER::Bridge::FFmpeg::AudioFrameInfo;

template <typename T, typename Convert>
void AppendSamples(const AudioFrameInfo& f, Pcm* out, Convert&& convert) {
    const std::size_t n = static_cast<std::size_t>(f.sample_count);
    const std::size_t ch = static_cast<std::size_t>(f.channels);
    const auto read = [&f](std::size_t index) {
        T v;
        std::memcpy(&v, f.data.data() + index * sizeof(T), sizeof(T));
        return v;
    };
    // Planes are concatenated; each may carry alignment padding.
    std::size_t plane = 0;
    for (std::size_t c = 0; c < ch; ++c) {
        auto& lane = out->ch[c];
        for (std::size_t i = 0; i < n; ++i) {
            lane.push_back(convert(
                read(f.planar ? plane / sizeof(T) + i : i * ch + c)));
        }
        if (f.planar) {
            plane += c < f.plane_sizes.size() && f.plane_sizes[c] > 0
                         ? static_cast<std::size_t>(f.plane_sizes[c])
                         : n * sizeof(T);
        }
    }
}

bool AppendFrame(const AudioFrameInfo& f, Pcm* out) {
    std::string fmt = f.sample_format;
    if (!fmt.empty() && fmt.back() == 'p') fmt.pop_back();
    const auto needs = [&f](std::size_t bytes) {
        return f.data.size() >= static_cast<std::size_t>(f.sample_count) *
                                    static_cast<std::size_t>(f.channels) *
                                    bytes;
    };
    if (fmt == "flt" && needs(4)) {
        AppendSamples<float>(f, out, [](float v) { return v; });
    } else if (fmt == "s16" && needs(2)) {
        AppendSamples<std::int16_t>(f, out, [](std::int16_t v) {
            return static_cast<float>(v) / 32768.0f;
        });
    } else if (fmt == "s32" && needs(4)) {
        AppendSamples<std::int32_t>(f, out, [](std::int32_t v) {
            return static_cast<float>(v / 2147483648.0);
        });
    } else if (fmt == "dbl" && needs(8)) {
        AppendSamples<double>(f, out, [](double v) {
            return static_cast<float>(v);
        });
    } else if (fmt == "u8" && needs(1)) {
        AppendSamples<std::uint8_t>(f, out, [](std::uint8_t v) {
            return (static_cast<float>(v) - 128.0f) / 128.0f;
        });
    } else {
        return false;
    }
    return true;
}

bool Fail(std::string* error, std::string text) {
    if (error != nullptr) *error = std::move(text);
    return false;
}

}  // namespace

bool LoadAudio(const std::string& utf8_path, Pcm* out,
               const std::function<bool(float)>& progress,
               std::string* error) {
    MediaDecoderPtr decoder = MakeBridgeDecoder();
    if (decoder == nullptr) return Fail(error, "no decoder available");
    decoder->EnableAudioTap(true);
    std::string open_error;
    if (!decoder->Open(utf8_path, &open_error)) {
        return Fail(error,
                    open_error.empty() ? "cannot open file" : open_error);
    }
    if (!decoder->HasAudio()) return Fail(error, "the file has no audio");

    Pcm pcm;
    pcm.sample_rate = 0;
    std::vector<AudioFrameInfo> frames;
    const auto drain = [&]() -> bool {
        frames.clear();
        decoder->ReadAudioFrames(&frames, 64);
        for (const AudioFrameInfo& f : frames) {
            if (f.sample_rate <= 0 || f.channels <= 0 ||
                f.sample_count <= 0) {
                continue;
            }
            if (pcm.sample_rate == 0) {
                pcm.sample_rate = f.sample_rate;
                pcm.ch.resize(static_cast<std::size_t>(f.channels));
            } else if (f.sample_rate != pcm.sample_rate ||
                       f.channels != pcm.Channels()) {
                return Fail(error, "the audio format changes mid-file");
            }
            if (!AppendFrame(f, &pcm)) {
                return Fail(error,
                            "unsupported sample format " + f.sample_format);
            }
        }
        return true;
    };

    const double total = decoder->GetDurationSeconds();
    std::vector<std::uint8_t> bgra;
    int w = 0, h = 0;
    // A decoder that stops delivering without reporting "drained" ends the
    // loop instead of spinning forever.
    int idle = 0;
    while (!decoder->AudioDrained() && idle < 2000) {
        const std::int64_t before = pcm.Frames();
        decoder->NextFrame(&bgra, &w, &h);
        if (!drain()) return false;
        idle = pcm.Frames() == before ? idle + 1 : 0;
        if (progress && total > 0.0 &&
            !progress(static_cast<float>(
                std::min(1.0, pcm.Seconds() / total)))) {
            return Fail(error, "cancelled");
        }
    }
    if (!drain()) return false;
    if (pcm.Frames() == 0) return Fail(error, "decoded audio is empty");
    *out = std::move(pcm);
    return true;
}

const std::vector<AudioFormat>& AudioFormats() {
    static const std::vector<AudioFormat> kFormats = {
        {"WAV 16-bit", "wav", "pcm_s16le", false},
        {"WAV 24-bit", "wav", "pcm_s24le", false},
        {"WAV 32-bit float", "wav", "pcm_f32le", false},
        {"FLAC", "flac", "flac", false},
        {"ALAC", "m4a", "alac", false},
        {"MP3", "mp3", "libmp3lame", true},
        {"AAC", "m4a", "aac", true},
        {"Opus", "opus", "libopus", true},
        {"Ogg Vorbis", "ogg", "libvorbis", true},
    };
    return kFormats;
}

const AudioFormat* FormatForPath(const std::string& utf8_path) {
    std::string ext = XER::Helper::Path::FromUtf8(utf8_path)
                          .extension()
                          .generic_string();
    ext = XER::Helper::String::ToLowerAscii(ext);
    if (ext.empty()) return nullptr;
    const AudioFormat* found = nullptr;
    for (const AudioFormat& f : AudioFormats()) {
        if (ext.substr(1) != f.extension) continue;
        // .m4a is ALAC or AAC; AAC is what people expect from it.
        if (found == nullptr || f.lossy) found = &f;
        if (ext == ".wav") break;
    }
    return found;
}

bool SaveAudio(const Pcm& source, const std::string& utf8_path,
               const AudioFormat& format, int kbps, std::string* error) {
    if (source.Frames() == 0) return Fail(error, "nothing to export");
    Pcm converted;
    const Pcm* pcm = &source;
    if (std::string(format.codec) == "libopus" &&
        source.sample_rate != 48000) {
        converted = source;
        if (!Resample(converted, 48000, error)) return false;
        pcm = &converted;
    }

    const std::filesystem::path target =
        XER::Helper::Path::FromUtf8(utf8_path);
    std::error_code ec;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    // The muxer picks the container by extension, so keep it last.
    std::filesystem::path temp = target;
    temp.replace_filename(target.stem().native() +
                          std::filesystem::path(".xer-tmp").native() +
                          target.extension().native());

    XER::Bridge::FFmpeg::EncodeAudioParams params;
    params.output_path =
        XER::Helper::Path::NormalizeUtf8Path(
            XER::Helper::Path::ToUtf8(temp));
    params.codec_name = format.codec;
    params.sample_rate = pcm->sample_rate;
    params.channels = pcm->Channels();
    params.bit_rate = format.lossy ? std::clamp(kbps, 32, 512) * 1000 : 0;

    constexpr std::int64_t kChunk = 4096;
    const std::int64_t frames = pcm->Frames();
    const std::size_t channels = pcm->ch.size();
    const auto provider = [&](std::size_t index, AudioFrameInfo* out,
                              std::string*) {
        const std::int64_t at = static_cast<std::int64_t>(index) * kChunk;
        const std::int64_t n = std::min(kChunk, frames - at);
        out->sample_rate = pcm->sample_rate;
        out->channels = pcm->Channels();
        out->sample_count = static_cast<int>(n);
        out->planar = false;
        out->sample_format = "flt";
        out->pts = at;
        out->best_effort_timestamp = at;
        out->data.resize(static_cast<std::size_t>(n) * channels *
                         sizeof(float));
        for (std::int64_t i = 0; i < n; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                const float v =
                    pcm->ch[c][static_cast<std::size_t>(at + i)];
                std::memcpy(out->data.data() +
                                (static_cast<std::size_t>(i) * channels +
                                 c) * sizeof(float),
                            &v, sizeof(float));
            }
        }
        return true;
    };
    if (!XER::Bridge::FFmpeg::EncodeAudioStream(
            params,
            static_cast<std::size_t>((frames + kChunk - 1) / kChunk),
            provider, error)) {
        std::filesystem::remove(temp, ec);
        return false;
    }
    std::string commit_error;
    if (!XER::Cache::CommitTempFile(temp, target, &commit_error)) {
        std::filesystem::remove(temp, ec);
        return Fail(error, commit_error);
    }
    return true;
}

// ---- player ----

AudioPlayer::AudioPlayer(SinkFactory factory)
    : factory_(factory ? std::move(factory)
                       : SinkFactory(&MakePlatformAudioSink)) {}

AudioPlayer::~AudioPlayer() { Stop(); }

void AudioPlayer::Play(std::shared_ptr<const Pcm> pcm, Range range,
                       bool loop) {
    Stop();
    if (pcm == nullptr) return;
    range.begin = std::clamp<std::int64_t>(range.begin, 0, pcm->Frames());
    range.end = std::clamp(range.end, range.begin, pcm->Frames());
    if (range.Empty()) return;
    stop_ = false;
    position_ = range.begin;
    playing_ = true;
    thread_ = std::thread(&AudioPlayer::Run, this, std::move(pcm), range,
                          loop);
}

void AudioPlayer::Stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    playing_ = false;
    level_l_ = level_r_ = 0.0f;
}

PeakLevels AudioPlayer::Levels() const { return {level_l_, level_r_}; }

void AudioPlayer::SetGainDb(float db) {
    gain_ = static_cast<float>(DbToLinear(db));
}

std::string AudioPlayer::TakeError() {
    std::lock_guard lock(error_mutex_);
    return std::exchange(error_, {});
}

void AudioPlayer::Run(std::shared_ptr<const Pcm> pcm, Range range,
                      bool loop) {
    std::string error;
    std::unique_ptr<IAudioSink> sink = factory_(&error);
    if (sink == nullptr && error.empty()) error = "no audio output device";
    constexpr int kChunk = 1024;
    std::vector<std::int16_t> out(kChunk * 2);
    const auto& left = pcm->ch[0];
    const auto& right = pcm->ch[pcm->ch.size() > 1 ? 1 : 0];
    std::int64_t pos = range.begin;
    while (sink != nullptr && !stop_) {
        if (pos >= range.end) {
            if (!loop) break;
            pos = range.begin;
        }
        const int n = static_cast<int>(
            std::min<std::int64_t>(kChunk, range.end - pos));
        const float gain = gain_;
        float peak_l = 0.0f, peak_r = 0.0f;
        for (int i = 0; i < n; ++i) {
            const std::size_t p = static_cast<std::size_t>(pos + i);
            const float l = left[p] * gain, r = right[p] * gain;
            peak_l = std::max(peak_l, std::abs(l));
            peak_r = std::max(peak_r, std::abs(r));
            out[static_cast<std::size_t>(i) * 2] =
                static_cast<std::int16_t>(std::lround(
                    std::clamp(l, -1.0f, 1.0f) * 32767.0f));
            out[static_cast<std::size_t>(i) * 2 + 1] =
                static_cast<std::int16_t>(std::lround(
                    std::clamp(r, -1.0f, 1.0f) * 32767.0f));
        }
        level_l_ = peak_l;
        level_r_ = peak_r;
        if (!sink->Write(out.data(), n, pcm->sample_rate)) {
            error = sink->LastError();
            if (error.empty()) error = "the audio device stopped";
            break;
        }
        pos += n;
        position_ = pos;
    }
    if (!error.empty()) {
        std::lock_guard lock(error_mutex_);
        error_ = std::move(error);
    }
    level_l_ = level_r_ = 0.0f;
    playing_ = false;
}

// ---- recorder ----

struct AudioRecorder::Impl {
    mutable std::mutex mutex;
    std::vector<float> samples;   // interleaved
    int rate = 0;
    int channels = 0;
    std::atomic<float> left{0.0f};
    std::atomic<float> right{0.0f};
#ifdef _WIN32
    XER::Audio::Core::WasapiCaptureSource source;
#endif
};

AudioRecorder::AudioRecorder() : impl_(std::make_unique<Impl>()) {}

AudioRecorder::~AudioRecorder() {
    if (Recording()) Stop();
}

bool AudioRecorder::Start(bool loopback, std::string* error) {
#ifdef _WIN32
    if (Recording()) return Fail(error, "already recording");
    {
        std::lock_guard lock(impl_->mutex);
        impl_->samples.clear();
        impl_->rate = impl_->channels = 0;
    }
    Impl* impl = impl_.get();
    return impl_->source.Start(
        {}, loopback,
        [impl](const float* data, std::uint32_t frames) {
            const int channels =
                static_cast<int>(impl->source.channels());
            if (channels <= 0 || data == nullptr) return;
            float l = 0.0f, r = 0.0f;
            const std::size_t ch = static_cast<std::size_t>(channels);
            for (std::size_t i = 0; i < frames; ++i) {
                l = std::max(l, std::abs(data[i * ch]));
                r = std::max(r, std::abs(data[i * ch + (ch > 1 ? 1 : 0)]));
            }
            impl->left = l;
            impl->right = r;
            std::lock_guard lock(impl->mutex);
            impl->rate = static_cast<int>(impl->source.sample_rate());
            impl->channels = channels;
            impl->samples.insert(impl->samples.end(), data,
                                 data + static_cast<std::size_t>(frames) *
                                            ch);
        },
        error);
#else
    (void)loopback;
    return Fail(error, "recording is only available on Windows");
#endif
}

Pcm AudioRecorder::Stop() {
#ifdef _WIN32
    impl_->source.Stop();
#endif
    impl_->left = impl_->right = 0.0f;
    std::lock_guard lock(impl_->mutex);
    Pcm out;
    if (impl_->rate <= 0 || impl_->channels <= 0) return out;
    const std::size_t ch = static_cast<std::size_t>(impl_->channels);
    out = Pcm::Silence(impl_->rate, impl_->channels,
                       static_cast<std::int64_t>(impl_->samples.size() /
                                                 ch));
    for (std::size_t c = 0; c < ch; ++c) {
        for (std::size_t i = 0; i < out.ch[c].size(); ++i) {
            out.ch[c][i] = impl_->samples[i * ch + c];
        }
    }
    impl_->samples.clear();
    // Surround endpoints capture 4-8 lanes; the editor works in stereo.
    if (out.Channels() > 2) SetChannelCount(out, 2);
    return out;
}

bool AudioRecorder::Recording() const {
#ifdef _WIN32
    return impl_->source.running();
#else
    return false;
#endif
}

double AudioRecorder::Seconds() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->rate > 0 && impl_->channels > 0
               ? static_cast<double>(impl_->samples.size()) /
                     impl_->channels / impl_->rate
               : 0.0;
}

PeakLevels AudioRecorder::Levels() const {
    return {impl_->left, impl_->right};
}

}  // namespace XER::VideoEditor::AudioEdit
