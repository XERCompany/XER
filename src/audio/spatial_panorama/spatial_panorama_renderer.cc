#include "spatial_panorama_renderer.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace XER::Audio::Spatial {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kSqrtHalf = 0.70710678118654752440f;

std::vector<float> SpeakerGains(PanoramaOutputMode mode, const SpatialCoordinate& input) {
	const SpatialCoordinate coordinate = NormalizeCoordinate(input);
	const CartesianCoordinate source = ToCartesian(coordinate);
	std::vector<float> gains(OutputChannelCount(mode), 0.0f);
	if (mode != PanoramaOutputMode::Surround51 && mode != PanoramaOutputMode::Surround71) {
		return gains;
	}
	const auto layout = SpeakerLayout(mode);
	float energy = 0.0f;
	for (size_t index = 0; index < layout.size(); ++index) {
		if (layout[index].name == "LFE") {
			gains[index] = 0.0f;
			continue;
		}
		const CartesianCoordinate speaker = ToCartesian({layout[index].azimuth_deg, layout[index].elevation_deg, 1.0f});
		const float projection = source.right * speaker.right + source.front * speaker.front + source.up * speaker.up;
		// The exponent gives a sharp but stable vector-amplitude lobe. Height
		// is folded into the horizontal bed by distributing some energy to
		// surround speakers instead of pretending that 5.1/7.1 has height channels.
		const float horizontal_lift = 1.0f - std::min(0.65f, std::abs(source.up) * 0.65f);
		const float lobe = std::pow(std::max(0.0f, projection * 0.5f + 0.5f), 2.2f);
		gains[index] = lobe * horizontal_lift * layout[index].gain;
		energy += gains[index] * gains[index];
	}
	if (energy > 0.000001f) {
		const float normalization = 1.0f / std::sqrt(energy);
		for (float& gain : gains) gain *= normalization;
	}
	return gains;
}

}  // namespace

PanoramaRenderer::PanoramaRenderer() = default;

bool PanoramaRenderer::Prepare(float sample_rate, size_t max_block_frames) {
	if (sample_rate <= 1000.0f || max_block_frames == 0) return false;
	sample_rate_ = sample_rate;
	max_block_frames_ = max_block_frames;
	if (!binaural_.Prepare(sample_rate_, max_block_frames_)) return false;
	filtered_mono_.assign(max_block_frames_, 0.0f);
	planar_output_.assign(8u, std::vector<float>(max_block_frames_, 0.0f));
	return true;
}

void PanoramaRenderer::SetCoordinate(const SpatialCoordinate& coordinate) {
	coordinate_ = NormalizeCoordinate(coordinate);
	binaural_.SetCoordinate(coordinate_);
}

void PanoramaRenderer::SetOutputMode(PanoramaOutputMode mode) {
	output_mode_ = mode;
}

void PanoramaRenderer::SetDepthMap(const DepthMap& depth_map) {
	depth_map_ = depth_map;
	binaural_.SetDepthMap(depth_map);
}

void PanoramaRenderer::SetExternalization(float amount) {
	binaural_.SetExternalization(amount);
}

void PanoramaRenderer::SetRoomSize(float room_size) {
	binaural_.SetRoomSize(room_size);
}

void PanoramaRenderer::Reset() {
	binaural_.Reset();
	distance_lowpass_.Reset();
}

bool PanoramaRenderer::RenderMonoBlock(const float* input, size_t frames, float* interleaved_output) {
	if (interleaved_output == nullptr) return false;
	if (!RenderMonoBlockPlanar(input, frames, &planar_output_)) return false;
	const size_t channels = output_channels();
	for (size_t frame = 0; frame < frames; ++frame) {
		for (size_t channel = 0; channel < channels; ++channel) {
			interleaved_output[frame * channels + channel] = planar_output_[channel][frame];
		}
	}
	return true;
}

bool PanoramaRenderer::RenderMonoBlockPlanar(const float* input, size_t frames, std::vector<std::vector<float>>* output) {
	if (input == nullptr || output == nullptr || frames == 0 || frames > max_block_frames_) return false;
	const size_t channels = output_channels();
	if (output->size() < channels) return false;
	for (size_t channel = 0; channel < channels; ++channel) {
		if ((*output)[channel].size() < frames) return false;
		std::fill((*output)[channel].begin(), (*output)[channel].begin() + static_cast<std::ptrdiff_t>(frames), 0.0f);
	}

	if (output_mode_ == PanoramaOutputMode::BinauralStereo) {
		return binaural_.ProcessBlock(input, frames, (*output)[0].data(), (*output)[1].data());
	}

	const DepthMapValue depth = depth_map_.Evaluate(coordinate_.distance_m);
	distance_lowpass_.Configure(XER::Audio::DSP::BiquadType::LowPass, sample_rate_, depth.lowpass_hz, 0.707f);
	for (size_t frame = 0; frame < frames; ++frame) {
		filtered_mono_[frame] = distance_lowpass_.ProcessSample(input[frame]) * depth.gain;
	}

	if (output_mode_ == PanoramaOutputMode::Stereo) {
		const float pan = std::clamp(ToCartesian(coordinate_).right, -1.0f, 1.0f);
		const float pan_angle = (pan + 1.0f) * kPi * 0.25f;
		const float left_gain = std::cos(pan_angle);
		const float right_gain = std::sin(pan_angle);
		for (size_t frame = 0; frame < frames; ++frame) {
			(*output)[0][frame] = filtered_mono_[frame] * left_gain;
			(*output)[1][frame] = filtered_mono_[frame] * right_gain;
		}
		return true;
	}

	if (output_mode_ == PanoramaOutputMode::AmbisonicsFoa) {
		const CartesianCoordinate direction = ToCartesian(coordinate_);
		for (size_t frame = 0; frame < frames; ++frame) {
			const float sample = filtered_mono_[frame];
			// ACN order W,Y,Z,X with SN3D normalization. Positive azimuth is
			// listener-right in XER coordinates, hence negative Ambisonics Y.
			(*output)[0][frame] = sample * kSqrtHalf;
			(*output)[1][frame] = sample * -direction.right;
			(*output)[2][frame] = sample * direction.up;
			(*output)[3][frame] = sample * direction.front;
		}
		return true;
	}

	const std::vector<float> gains = SpeakerGains(output_mode_, coordinate_);
	for (size_t frame = 0; frame < frames; ++frame) {
		for (size_t channel = 0; channel < channels; ++channel) {
			(*output)[channel][frame] = filtered_mono_[frame] * gains[channel];
		}
	}
	return true;
}

std::string PanoramaRenderer::GetReport() const {
	std::ostringstream out;
	out << "PanoramaRenderer: mode=" << OutputModeName(output_mode_)
	    << " channels=" << output_channels()
	    << " az=" << coordinate_.azimuth_deg
	    << " el=" << coordinate_.elevation_deg
	    << " dist=" << coordinate_.distance_m
	    << "; " << binaural_.GetReport();
	return out.str();
}

bool EncodeMonoToAmbisonicsFoa(
	const float* input,
	size_t frames,
	const SpatialCoordinate& coordinate,
	float* interleaved_foa_output) {
	if (input == nullptr || interleaved_foa_output == nullptr) return false;
	const CartesianCoordinate direction = ToCartesian(coordinate);
	for (size_t frame = 0; frame < frames; ++frame) {
		const float sample = input[frame];
		interleaved_foa_output[frame * 4u + 0u] = sample * kSqrtHalf;
		interleaved_foa_output[frame * 4u + 1u] = sample * -direction.right;
		interleaved_foa_output[frame * 4u + 2u] = sample * direction.up;
		interleaved_foa_output[frame * 4u + 3u] = sample * direction.front;
	}
	return true;
}

bool DecodeAmbisonicsFoaToStereo(
	const float* interleaved_foa_input,
	size_t frames,
	float* interleaved_stereo_output) {
	if (interleaved_foa_input == nullptr || interleaved_stereo_output == nullptr) return false;
	for (size_t frame = 0; frame < frames; ++frame) {
		const float w = interleaved_foa_input[frame * 4u + 0u];
		const float y = interleaved_foa_input[frame * 4u + 1u];
		const float z = interleaved_foa_input[frame * 4u + 2u];
		const float x = interleaved_foa_input[frame * 4u + 3u];
		// Lightweight virtual-speaker decoder for headphones/stereo monitoring.
		// Z contributes a small centered height cue rather than a hard pan.
		const float left = w * 0.52f + x * 0.58f + y * 0.48f + z * 0.10f;
		const float right = w * 0.52f + x * 0.58f - y * 0.48f + z * 0.10f;
		interleaved_stereo_output[frame * 2u] = left * 0.62f;
		interleaved_stereo_output[frame * 2u + 1u] = right * 0.62f;
	}
	return true;
}

bool DownmixSurroundToStereo(
	const std::vector<std::vector<float>>& surround_channels,
	PanoramaOutputMode surround_mode,
	float* interleaved_stereo_output) {
	if (interleaved_stereo_output == nullptr) return false;
	const size_t expected = OutputChannelCount(surround_mode);
	if (surround_channels.size() < expected || expected < 6u) return false;
	const size_t frames = surround_channels[0].size();
	for (const auto& channel : surround_channels) {
		if (channel.size() != frames) return false;
	}
	for (size_t frame = 0; frame < frames; ++frame) {
		const float left = surround_channels[0][frame];
		const float right = surround_channels[1][frame];
		const float center = surround_channels[2][frame];
		const float lfe = surround_channels[3][frame];
		const float ls = surround_channels[4][frame];
		const float rs = surround_channels[5][frame];
		float back_left = 0.0f;
		float back_right = 0.0f;
		if (surround_mode == PanoramaOutputMode::Surround71) {
			back_left = surround_channels[6][frame];
			back_right = surround_channels[7][frame];
		}
		interleaved_stereo_output[frame * 2u] =
			(left + center * 0.707f + ls * 0.72f + back_left * 0.82f + lfe * 0.18f) * 0.68f;
		interleaved_stereo_output[frame * 2u + 1u] =
			(right + center * 0.707f + rs * 0.72f + back_right * 0.82f + lfe * 0.18f) * 0.68f;
	}
	return true;
}

}  // namespace XER::Audio::Spatial
