#include "xer_spatial_audio.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "audio/spatial_panorama/spatial_panorama_renderer.h"
#include "xer_audio_file.h"

namespace XER::AndroidAudio {
namespace {

std::string Lowercase(std::string value) {
	for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return value;
}

std::string Extension(const std::string& path) {
	const size_t dot = path.find_last_of('.');
	return dot == std::string::npos ? "" : Lowercase(path.substr(dot + 1));
}

void SetError(std::string* error, const std::string& value) {
	if (error != nullptr) *error = value;
}

}  // namespace

bool ParseSpatialMode(const std::string& name, XER::Audio::Spatial::PanoramaOutputMode* mode) {
	if (mode == nullptr) return false;
	const std::string normalized = Lowercase(name);
	if (normalized == "binaural" || normalized == "binaural_stereo" || normalized == "hrtf") {
		*mode = XER::Audio::Spatial::PanoramaOutputMode::BinauralStereo;
		return true;
	}
	if (normalized == "stereo") {
		*mode = XER::Audio::Spatial::PanoramaOutputMode::Stereo;
		return true;
	}
	if (normalized == "5.1" || normalized == "surround51" || normalized == "surround_5_1") {
		*mode = XER::Audio::Spatial::PanoramaOutputMode::Surround51;
		return true;
	}
	if (normalized == "7.1" || normalized == "surround71" || normalized == "surround_7_1") {
		*mode = XER::Audio::Spatial::PanoramaOutputMode::Surround71;
		return true;
	}
	if (normalized == "ambisonics" || normalized == "foa" || normalized == "ambisonics_foa") {
		*mode = XER::Audio::Spatial::PanoramaOutputMode::AmbisonicsFoa;
		return true;
	}
	return false;
}

std::string SupportedSpatialModes() {
	return "binaural;stereo;5.1;7.1;ambisonics_foa";
}

bool ApplySpatialPanoramaToFile(
	const std::string& input_path,
	const std::string& output_path,
	float azimuth_deg,
	float elevation_deg,
	float distance_m,
	const std::string& output_mode,
	std::string* error) {
	if (Extension(output_path) != "wav") {
		SetError(error, "spatial panorama output must be .wav so multichannel PCM channel order is preserved");
		return false;
	}
	XER::Audio::Spatial::PanoramaOutputMode mode;
	if (!ParseSpatialMode(output_mode, &mode)) {
		SetError(error, "unsupported spatial mode: " + output_mode);
		return false;
	}
	AudioBuffer audio;
	if (!LoadAudioFile(input_path, &audio, error)) return false;
	const size_t frames = audio.FrameCount();
	if (frames == 0) {
		SetError(error, "input audio is empty");
		return false;
	}

	std::vector<float> mono(frames, 0.0f);
	const size_t input_channels = static_cast<size_t>(std::max(1, audio.channels));
	for (size_t frame = 0; frame < frames; ++frame) {
		float sum = 0.0f;
		for (size_t channel = 0; channel < input_channels; ++channel) {
			sum += audio.samples[frame * input_channels + channel];
		}
		mono[frame] = sum / static_cast<float>(input_channels);
	}

	XER::Audio::Spatial::PanoramaRenderer renderer;
	constexpr size_t kBlockFrames = 512;
	if (!renderer.Prepare(static_cast<float>(audio.sample_rate), kBlockFrames)) {
		SetError(error, "failed to initialize XER 3D Panorama renderer");
		return false;
	}
	renderer.SetOutputMode(mode);
	renderer.SetCoordinate({azimuth_deg, elevation_deg, distance_m});
	renderer.SetExternalization(0.82f);
	renderer.SetRoomSize(0.58f);

	const size_t output_channels = renderer.output_channels();
	std::vector<std::vector<float>> planar(output_channels, std::vector<float>(kBlockFrames, 0.0f));
	AudioBuffer output;
	output.sample_rate = audio.sample_rate;
	output.channels = static_cast<int>(output_channels);
	output.source_format = "wav";
	output.samples.assign(frames * output_channels, 0.0f);

	for (size_t offset = 0; offset < frames; offset += kBlockFrames) {
		const size_t block = std::min(kBlockFrames, frames - offset);
		if (!renderer.RenderMonoBlockPlanar(mono.data() + offset, block, &planar)) {
			SetError(error, "XER 3D Panorama rendering failed at frame " + std::to_string(offset));
			return false;
		}
		for (size_t frame = 0; frame < block; ++frame) {
			for (size_t channel = 0; channel < output_channels; ++channel) {
				output.samples[(offset + frame) * output_channels + channel] = planar[channel][frame];
			}
		}
	}
	return SaveAudioFile(output_path, output, error);
}

}  // namespace XER::AndroidAudio
