#include "pcm_format.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace XER::Audio::CodecIO {
namespace {

uint32_t ReadUnsigned(const uint8_t* data, size_t bytes, bool little_endian) {
	uint32_t value = 0;
	if (little_endian) {
		for (size_t index = 0; index < bytes; ++index) value |= static_cast<uint32_t>(data[index]) << (index * 8u);
	} else {
		for (size_t index = 0; index < bytes; ++index) value = (value << 8u) | data[index];
	}
	return value;
}

void WriteUnsigned(uint8_t* data, uint32_t value, size_t bytes, bool little_endian) {
	if (little_endian) {
		for (size_t index = 0; index < bytes; ++index) data[index] = static_cast<uint8_t>((value >> (index * 8u)) & 0xffu);
	} else {
		for (size_t index = 0; index < bytes; ++index) data[index] = static_cast<uint8_t>((value >> ((bytes - 1u - index) * 8u)) & 0xffu);
	}
}

int32_t SignExtend(uint32_t value, size_t bits) {
	const uint32_t sign = bits == 32u ? 0x80000000u : (1u << (bits - 1u));
	int64_t signed_value = static_cast<int64_t>(value);
	if ((value & sign) != 0u) {
		signed_value -= (int64_t{1} << bits);
	}
	return static_cast<int32_t>(signed_value);
}

}  // namespace

size_t PcmBitsPerSample(PcmSampleFormat format) {
	switch (format) {
		case PcmSampleFormat::Unsigned8: return 8u;
		case PcmSampleFormat::Signed16: return 16u;
		case PcmSampleFormat::Signed24: return 24u;
		case PcmSampleFormat::Signed32: return 32u;
		case PcmSampleFormat::Float32: return 32u;
		case PcmSampleFormat::Float64: return 64u;
	}
	return 0u;
}

size_t PcmBytesPerSample(PcmSampleFormat format) {
	return PcmBitsPerSample(format) / 8u;
}

size_t PcmBytesPerFrame(const PcmFormat& format) {
	return static_cast<size_t>(std::max(0, format.channels)) * PcmBytesPerSample(format.sample_format);
}

bool IsValidPcmFormat(const PcmFormat& format) {
	return format.sample_rate > 0 && format.channels > 0 && format.channels <= 64 && PcmBytesPerSample(format.sample_format) > 0u;
}

PcmChannelLayout GuessPcmChannelLayout(int channels) {
	switch (channels) {
		case 1: return PcmChannelLayout::Mono;
		case 2: return PcmChannelLayout::Stereo;
		case 6: return PcmChannelLayout::Surround51;
		case 8: return PcmChannelLayout::Surround71;
		default: return PcmChannelLayout::Unknown;
	}
}

std::string PcmChannelLayoutName(PcmChannelLayout layout) {
	switch (layout) {
		case PcmChannelLayout::Mono: return "mono";
		case PcmChannelLayout::Stereo: return "stereo";
		case PcmChannelLayout::Surround51: return "5.1 (L,R,C,LFE,LS,RS)";
		case PcmChannelLayout::Surround71: return "7.1 (L,R,C,LFE,LS,RS,BL,BR)";
		case PcmChannelLayout::Unknown: return "unknown";
	}
	return "unknown";
}

std::string DescribePcmFormat(const PcmFormat& format) {
	std::ostringstream out;
	out << format.sample_rate << " Hz, " << format.channels << " ch "
	    << PcmChannelLayoutName(GuessPcmChannelLayout(format.channels))
	    << ", " << PcmBitsPerSample(format.sample_format) << "-bit "
	    << (format.little_endian ? "LE" : "BE");
	return out.str();
}

double PcmDurationSeconds(size_t bytes, const PcmFormat& format) {
	if (!IsValidPcmFormat(format)) return 0.0;
	const size_t frame_bytes = PcmBytesPerFrame(format);
	if (frame_bytes == 0u) return 0.0;
	return static_cast<double>(bytes / frame_bytes) / static_cast<double>(format.sample_rate);
}

bool DecodePcmToFloat32(
	const uint8_t* input,
	size_t input_bytes,
	const PcmFormat& format,
	std::vector<float>* interleaved_output) {
	if (input == nullptr || interleaved_output == nullptr || !IsValidPcmFormat(format)) return false;
	const size_t sample_bytes = PcmBytesPerSample(format.sample_format);
	if (sample_bytes == 0u || input_bytes % sample_bytes != 0u) return false;
	const size_t sample_count = input_bytes / sample_bytes;
	interleaved_output->assign(sample_count, 0.0f);
	for (size_t sample = 0; sample < sample_count; ++sample) {
		const uint8_t* data = input + sample * sample_bytes;
		float value = 0.0f;
		switch (format.sample_format) {
			case PcmSampleFormat::Unsigned8:
				value = (static_cast<float>(data[0]) - 128.0f) / 128.0f;
				break;
			case PcmSampleFormat::Signed16:
				value = static_cast<float>(SignExtend(ReadUnsigned(data, 2u, format.little_endian), 16u)) / 32768.0f;
				break;
			case PcmSampleFormat::Signed24:
				value = static_cast<float>(SignExtend(ReadUnsigned(data, 3u, format.little_endian), 24u)) / 8388608.0f;
				break;
			case PcmSampleFormat::Signed32:
				value = static_cast<float>(SignExtend(ReadUnsigned(data, 4u, format.little_endian), 32u)) / 2147483648.0f;
				break;
			case PcmSampleFormat::Float32: {
				uint32_t bits = ReadUnsigned(data, 4u, format.little_endian);
				std::memcpy(&value, &bits, sizeof(value));
				break;
			}
			case PcmSampleFormat::Float64: {
				uint64_t bits = 0;
				if (format.little_endian) {
					for (size_t index = 0; index < 8u; ++index) bits |= static_cast<uint64_t>(data[index]) << (index * 8u);
				} else {
					for (size_t index = 0; index < 8u; ++index) bits = (bits << 8u) | data[index];
				}
				double wide = 0.0;
				std::memcpy(&wide, &bits, sizeof(wide));
				value = static_cast<float>(wide);
				break;
			}
		}
		(*interleaved_output)[sample] = value;
	}
	return true;
}

bool EncodeFloat32ToPcm(
	const float* input,
	size_t frames,
	const PcmFormat& format,
	std::vector<uint8_t>* output) {
	if (input == nullptr || output == nullptr || !IsValidPcmFormat(format)) return false;
	const size_t sample_bytes = PcmBytesPerSample(format.sample_format);
	const size_t sample_count = frames * static_cast<size_t>(format.channels);
	output->assign(sample_count * sample_bytes, 0u);
	for (size_t sample = 0; sample < sample_count; ++sample) {
		const float value = std::clamp(input[sample], -1.0f, 1.0f);
		uint8_t* data = output->data() + sample * sample_bytes;
		switch (format.sample_format) {
			case PcmSampleFormat::Unsigned8:
				data[0] = static_cast<uint8_t>(std::lround((value + 1.0f) * 127.5f));
				break;
			case PcmSampleFormat::Signed16:
				WriteUnsigned(data, static_cast<uint16_t>(static_cast<int16_t>(std::lround(value * 32767.0f))), 2u, format.little_endian);
				break;
			case PcmSampleFormat::Signed24:
				WriteUnsigned(data, static_cast<uint32_t>(static_cast<int32_t>(std::lround(value * 8388607.0f))) & 0x00ffffffu, 3u, format.little_endian);
				break;
			case PcmSampleFormat::Signed32:
				WriteUnsigned(data, static_cast<uint32_t>(static_cast<int32_t>(std::llround(static_cast<double>(value) * 2147483647.0))), 4u, format.little_endian);
				break;
			case PcmSampleFormat::Float32: {
				uint32_t bits = 0;
				std::memcpy(&bits, &input[sample], sizeof(bits));
				WriteUnsigned(data, bits, 4u, format.little_endian);
				break;
			}
			case PcmSampleFormat::Float64: {
				const double wide = static_cast<double>(input[sample]);
				uint64_t bits = 0;
				std::memcpy(&bits, &wide, sizeof(bits));
				if (format.little_endian) {
					for (size_t index = 0; index < 8u; ++index) data[index] = static_cast<uint8_t>((bits >> (index * 8u)) & 0xffu);
				} else {
					for (size_t index = 0; index < 8u; ++index) data[index] = static_cast<uint8_t>((bits >> ((7u - index) * 8u)) & 0xffu);
				}
				break;
			}
		}
	}
	return true;
}

}  // namespace XER::Audio::CodecIO
