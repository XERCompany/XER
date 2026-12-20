#include "xer_audio_file.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

#include "audio/file_io_codecs/codec_wav_pcm.h"

#ifndef XER_ANDROID_HAVE_COMPRESSED_CODECS
#define XER_ANDROID_HAVE_COMPRESSED_CODECS 0
#endif

#if XER_ANDROID_HAVE_COMPRESSED_CODECS
#include "audio/file_io_codecs/codec_mp3_lame.h"
#include "audio/file_io_codecs/codec_ogg_vorbis.h"
#endif

namespace XER::AndroidAudio {
namespace {

void SetError(std::string* error, const std::string& value) {
    if (error != nullptr) {
        *error = value;
    }
}

#if XER_ANDROID_HAVE_COMPRESSED_CODECS
std::vector<float> MixToMono(const AudioBuffer& audio) {
    if (audio.channels == 1) {
        return audio.samples;
    }
    const size_t frames = audio.FrameCount();
    std::vector<float> mono(frames, 0.0f);
    for (size_t frame = 0; frame < frames; ++frame) {
        float sum = 0.0f;
        for (int channel = 0; channel < audio.channels; ++channel) {
            sum += audio.samples[frame * static_cast<size_t>(audio.channels) + static_cast<size_t>(channel)];
        }
        mono[frame] = sum / static_cast<float>(std::max(1, audio.channels));
    }
    return mono;
}
#endif

}  // namespace

std::string LowercaseExtension(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) {
        return {};
    }
    std::string extension = path.substr(dot);
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return extension;
}

bool ReadBinaryFile(const std::string& path, std::vector<uint8_t>* output, std::string* error) {
    if (output == nullptr) {
        SetError(error, "invalid output buffer");
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        SetError(error, "cannot open input file: " + path);
        return false;
    }
    output->assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    if (output->empty()) {
        SetError(error, "input file is empty: " + path);
        return false;
    }
    if (error) error->clear();
    return true;
}

bool WriteBinaryFile(const std::string& path, const std::vector<uint8_t>& bytes, std::string* error) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream.is_open()) {
        SetError(error, "cannot open output file: " + path);
        return false;
    }
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    if (!stream.good()) {
        SetError(error, "failed to write output file: " + path);
        return false;
    }
    if (error) error->clear();
    return true;
}

bool LoadAudioFile(const std::string& path, AudioBuffer* output, std::string* error) {
    if (output == nullptr) {
        SetError(error, "invalid decode output");
        return false;
    }

    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(path, &bytes, error)) {
        return false;
    }

    const std::string extension = LowercaseExtension(path);
    AudioBuffer decoded;
    decoded.source_format = extension.empty() ? "unknown" : extension.substr(1);

    if (extension == ".wav") {
        if (!XER::Audio::CodecIO::WavPcmCodec().Decode16(
                bytes.data(), bytes.size(), decoded.samples, &decoded.sample_rate, &decoded.channels)) {
            SetError(error, "XER WAV decoder rejected the file");
            return false;
        }
        *output = std::move(decoded);
        return true;
    }

#if XER_ANDROID_HAVE_COMPRESSED_CODECS
    if (extension == ".mp3") {
        if (!XER::Audio::CodecIO::Mp3LameCodec().Decode(bytes.data(), bytes.size(), decoded.samples)) {
            SetError(error, "XER MP3 decoder failed (FFmpeg backend unavailable or unsupported stream)");
            return false;
        }
        // XER's compressed codec facade currently returns mono float PCM.
        decoded.sample_rate = 44100;
        decoded.channels = 1;
        *output = std::move(decoded);
        return true;
    }
    if (extension == ".ogg") {
        if (!XER::Audio::CodecIO::OggVorbisCodec().Decode(bytes.data(), bytes.size(), decoded.samples)) {
            SetError(error, "XER OGG decoder failed (FFmpeg backend unavailable or unsupported stream)");
            return false;
        }
        decoded.sample_rate = 44100;
        decoded.channels = 1;
        *output = std::move(decoded);
        return true;
    }
#else
    if (extension == ".mp3" || extension == ".ogg") {
        SetError(error, "compressed XER codecs are not linked; build the third_party prefix first");
        return false;
    }
#endif

    SetError(error, "unsupported input format '" + extension + "' (expected wav/mp3/ogg)");
    return false;
}

bool SaveAudioFile(const std::string& path, const AudioBuffer& audio, std::string* error) {
    if (audio.samples.empty() || audio.sample_rate <= 0 || audio.channels <= 0 ||
        audio.samples.size() % audio.channels != 0 ||
        !std::all_of(audio.samples.begin(), audio.samples.end(), [](float x) { return std::isfinite(x); })) {
        SetError(error, "invalid audio buffer");
        return false;
    }

    const std::string extension = LowercaseExtension(path);
    const size_t frames = audio.FrameCount();
    std::vector<uint8_t> encoded;

    if (extension == ".wav") {
        if (!XER::Audio::CodecIO::WavPcmCodec().Encode16(
                audio.samples.data(), frames, encoded, audio.sample_rate, audio.channels)) {
            SetError(error, "XER WAV encoder failed");
            return false;
        }
        return WriteBinaryFile(path, encoded, error);
    }

#if XER_ANDROID_HAVE_COMPRESSED_CODECS
    if (extension == ".mp3") {
        if (!XER::Audio::CodecIO::Mp3LameCodec().EncodeInterleaved(
                audio.samples.data(), frames, audio.sample_rate, audio.channels, encoded)) {
            SetError(error, "XER MP3 encoder failed (lame/FFmpeg backend unavailable)");
            return false;
        }
        return WriteBinaryFile(path, encoded, error);
    }
    if (extension == ".ogg") {
        const std::vector<float> mono = MixToMono(audio);
        if (!XER::Audio::CodecIO::OggVorbisCodec().Encode(mono.data(), frames, encoded)) {
            SetError(error, "XER OGG encoder failed (FFmpeg backend unavailable)");
            return false;
        }
        return WriteBinaryFile(path, encoded, error);
    }
#else
    if (extension == ".mp3" || extension == ".ogg") {
        SetError(error, "compressed XER codecs are not linked; build the third_party prefix first");
        return false;
    }
#endif

    SetError(error, "unsupported output format '" + extension + "' (expected wav/mp3/ogg)");
    return false;
}

bool ConvertAudioFile(const std::string& input_path, const std::string& output_path, std::string* error) {
    AudioBuffer audio;
    if (!LoadAudioFile(input_path, &audio, error)) {
        return false;
    }
    return SaveAudioFile(output_path, audio, error);
}

}  // namespace XER::AndroidAudio
