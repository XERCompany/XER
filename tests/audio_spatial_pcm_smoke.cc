#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

#include "audio/effects_rack/fx_voice_transformer.h"
#include "audio/file_io_codecs/pcm_format.h"
#include "audio/spatial_panorama/fx_spatial_panorama.h"
#include "audio/spatial_panorama/spatial_hrtf_model.h"

namespace {

bool NearlyLess(float a, float b) {
	return a < b - 0.0001f;
}

}  // namespace

int main() {
	using XER::Audio::Spatial::DepthMap;
	using XER::Audio::Spatial::FxSpatialPanorama;
	using XER::Audio::Spatial::HrtfDirectionalModel;
	using XER::Audio::Spatial::PanoramaOutputMode;

	DepthMap depth = DepthMap::InverseDistance(48000.0f);
	if (!NearlyLess(depth.Evaluate(8.0f).gain, depth.Evaluate(1.0f).gain)) {
		std::cerr << "depth gain must decrease with distance\n";
		return 1;
	}
	if (!NearlyLess(depth.Evaluate(20.0f).lowpass_hz, depth.Evaluate(1.0f).lowpass_hz)) {
		std::cerr << "distance absorption must lower lowpass frequency\n";
		return 2;
	}

	HrtfDirectionalModel hrtf;
	if (!hrtf.Prepare(48000.0f)) return 3;
	const auto cues = hrtf.Evaluate({60.0f, 0.0f, 1.0f});
	if (!(cues.left_delay_samples > cues.right_delay_samples && cues.left_gain < cues.right_gain)) {
		std::cerr << "right-side source must reach the right ear earlier and stronger\n";
		return 4;
	}

	constexpr size_t frames = 1024;
	std::vector<float> input(frames);
	for (size_t index = 0; index < frames; ++index) {
		input[index] = 0.2f * std::sin(2.0f * 3.14159265358979323846f * 440.0f * static_cast<float>(index) / 48000.0f);
	}

	FxSpatialPanorama panorama;
	if (!panorama.Initialize(48000.0f, frames)) return 5;
	panorama.SetPosition(65.0f, 12.0f, 2.5f);
	panorama.SetOutputMode(PanoramaOutputMode::BinauralStereo);
	std::vector<float> binaural(frames * 2u, 0.0f);
	if (!panorama.ProcessBlock(input.data(), frames, binaural.data())) return 6;
	float left_peak = 0.0f;
	float right_peak = 0.0f;
	float lr_difference = 0.0f;
	for (size_t frame = 0; frame < frames; ++frame) {
		left_peak = std::max(left_peak, std::abs(binaural[frame * 2u]));
		right_peak = std::max(right_peak, std::abs(binaural[frame * 2u + 1u]));
		lr_difference = std::max(lr_difference, std::abs(binaural[frame * 2u] - binaural[frame * 2u + 1u]));
	}
	if (left_peak < 0.005f || right_peak < 0.005f || lr_difference < 0.002f) {
		std::cerr << "binaural render is silent or not directional\n";
		return 7;
	}

	panorama.SetOutputMode(PanoramaOutputMode::Surround51);
	std::vector<float> surround(frames * 6u, 0.0f);
	if (!panorama.ProcessBlock(input.data(), frames, surround.data())) return 8;
	float surround_peak = 0.0f;
	for (float sample : surround) surround_peak = std::max(surround_peak, std::abs(sample));
	if (surround_peak < 0.005f) return 9;

	std::vector<uint8_t> pcm;
	std::vector<float> pcm_back;
	XER::Audio::CodecIO::PcmFormat pcm_format;
	pcm_format.channels = 1;
	pcm_format.sample_rate = 48000;
	pcm_format.sample_format = XER::Audio::CodecIO::PcmSampleFormat::Signed24;
	pcm_format.little_endian = false;
	if (!XER::Audio::CodecIO::EncodeFloat32ToPcm(input.data(), frames, pcm_format, &pcm)) return 10;
	if (!XER::Audio::CodecIO::DecodePcmToFloat32(pcm.data(), pcm.size(), pcm_format, &pcm_back)) return 11;
	float pcm_error = 0.0f;
	for (size_t index = 0; index < frames; ++index) {
		pcm_error = std::max(pcm_error, std::abs(input[index] - pcm_back[index]));
	}
	if (pcm_error > 0.000001f) {
		std::cerr << "pcm24 roundtrip error: " << pcm_error << "\n";
		return 12;
	}

	XER::Audio::FX::FxVoiceTransformer voice;
	if (!voice.Initialize(48000.0f, frames)) return 13;
	voice.SetPreset(XER::Audio::FX::VoiceTransformPreset::Robot);
	std::vector<float> voice_output(frames, 0.0f);
	if (!voice.ProcessBlock(input.data(), frames, voice_output.data())) return 14;
	float voice_difference = 0.0f;
	for (size_t index = 0; index < frames; ++index) {
		voice_difference = std::max(voice_difference, std::abs(input[index] - voice_output[index]));
	}
	if (voice_difference < 0.01f) return 15;

	std::cout << "audio spatial/pcm/voice smoke passed\n";
	return 0;
}
