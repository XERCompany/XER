#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace XER::Audio::CodecIO {

enum class PcmSampleFormat {
	Unsigned8,
	Signed16,
	Signed24,
	Signed32,
	Float32,
	Float64,
};

enum class PcmChannelLayout {
	Mono,
	Stereo,
	Surround51,
	Surround71,
	Unknown,
};

struct PcmFormat {
	int sample_rate = 48000;
	int channels = 2;
	PcmSampleFormat sample_format = PcmSampleFormat::Float32;
	bool little_endian = true;
};

size_t PcmBitsPerSample(PcmSampleFormat format);
size_t PcmBytesPerSample(PcmSampleFormat format);
size_t PcmBytesPerFrame(const PcmFormat& format);
bool IsValidPcmFormat(const PcmFormat& format);
PcmChannelLayout GuessPcmChannelLayout(int channels);
std::string PcmChannelLayoutName(PcmChannelLayout layout);
std::string DescribePcmFormat(const PcmFormat& format);
double PcmDurationSeconds(size_t bytes, const PcmFormat& format);

bool DecodePcmToFloat32(
	const uint8_t* input,
	size_t input_bytes,
	const PcmFormat& format,
	std::vector<float>* interleaved_output);

bool EncodeFloat32ToPcm(
	const float* input,
	size_t frames,
	const PcmFormat& format,
	std::vector<uint8_t>* output);

}  // namespace XER::Audio::CodecIO
