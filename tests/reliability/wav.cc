#include "audio/file_io_codecs/codec_wav_pcm.h"
#include "jni/xer_audio_analyzer.h"
#include "jni/xer_audio_file.h"
#include "audio/dsp_algorithms/dsp_windowing_functions.h"
#include "check.h"
#include <cmath>
#include <filesystem>
#include <limits>

int main() {
    using namespace XER::AndroidAudio;
    using XER::AsyncIO::IO::LogDebug::DumpHelper;
    CHECK(DumpHelper::HexDump(nullptr, 1).empty());
    const uint8_t tag[] = {0x41, 0x42};
    CHECK(DumpHelper::HexDump(tag, 2, 2).find("|AB|") != std::string::npos);
    using XER::Audio::DSP::WindowingFunctions;
    CHECK(WindowingFunctions::GenerateHann(0).empty());
    CHECK(WindowingFunctions::GenerateSqrtHann(1).at(0) == 1);
    CHECK(WindowingFunctions::GenerateHamming(1).at(0) == 1);
    CHECK(WindowingFunctions::GenerateBlackman(1).at(0) == 1);
    AudioBuffer audio;
    audio.channels = 2;
    audio.sample_rate = 48000;
    audio.samples = {0.25f, 0.5f, 0.0f};
    AudioProbeReport report;
    std::string error;
    const std::string path = "roundtrip.WAV";
    CHECK(!AnalyzeAudioBuffer(audio, &report, &error));
    CHECK(!SaveAudioFile(path, audio, &error));
    audio.samples.push_back(std::numeric_limits<float>::quiet_NaN());
    CHECK(!AnalyzeAudioBuffer(audio, &report, &error));
    CHECK(!SaveAudioFile(path, audio, &error));

    audio.samples.clear();
    for (int i = 0; i < 4800; ++i) {
        const float sample = 0.5f * std::sin(6.283185307f * 440 * i / audio.sample_rate);
        audio.samples.push_back(sample);
        audio.samples.push_back(sample / 2);
    }
    CHECK(SaveAudioFile(path, audio, &error) && error.empty());
    CHECK(AnalyzeAudioFile(path, &report, &error));
    CHECK(report.frames == 4800 && report.channels == 2 && report.sample_rate == 48000);
    CHECK(std::abs(report.peak - 0.5) < 0.001 && std::abs(report.dominant_frequency_hz - 440) < 25);
    AudioBuffer loaded;
    CHECK(LoadAudioFile(path, &loaded, &error));
    std::filesystem::remove(path);
    CHECK(loaded.samples.size() == audio.samples.size());
    for (std::size_t i = 0; i < loaded.samples.size(); ++i)
        CHECK(std::abs(loaded.samples[i] - audio.samples[i]) < 0.001f);

    XER::Audio::CodecIO::WavPcmCodec codec;
    std::vector<uint8_t> bytes;
    CHECK(!codec.Encode16(audio.samples.data(), SIZE_MAX, bytes, 48000, 2));
    CHECK(!codec.Encode16(audio.samples.data(), 1, bytes, 48000, 65536));
    CHECK(codec.Encode16(audio.samples.data(), 1, bytes, 48000, 2));
    CHECK(!codec.Decode16(bytes.data(), bytes.size() - 1, loaded.samples, nullptr, nullptr));
    for (int i = 24; i < 28; ++i) bytes[i] = 0;
    CHECK(!codec.Decode16(bytes.data(), bytes.size(), loaded.samples, nullptr, nullptr));
}
