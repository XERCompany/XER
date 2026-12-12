#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"
#include "spatial_binaural_panner.h"
#include "spatial_depth_map.h"
#include "spatial_panorama_types.h"

namespace XER::Audio::Spatial {

// 3D Panorama Audio renderer: one mono source positioned in azimuth,
// elevation and depth, rendered to binaural headphones, stereo, 5.1/7.1
// surround or first-order Ambisonics (ACN channel order, SN3D normalization).
class PanoramaRenderer {
public:
	PanoramaRenderer();

	bool Prepare(float sample_rate, size_t max_block_frames);
	void SetCoordinate(const SpatialCoordinate& coordinate);
	void SetOutputMode(PanoramaOutputMode mode);
	void SetDepthMap(const DepthMap& depth_map);
	void SetExternalization(float amount);
	void SetRoomSize(float room_size);
	void Reset();

	PanoramaOutputMode output_mode() const { return output_mode_; }
	size_t output_channels() const { return OutputChannelCount(output_mode_); }

	bool RenderMonoBlock(const float* input, size_t frames, float* interleaved_output);
	bool RenderMonoBlockPlanar(const float* input, size_t frames, std::vector<std::vector<float>>* output);
	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	size_t max_block_frames_ = 0;
	SpatialCoordinate coordinate_;
	PanoramaOutputMode output_mode_ = PanoramaOutputMode::BinauralStereo;
	DepthMap depth_map_;
	BinauralPanner binaural_;
	XER::Audio::DSP::BiquadProcessor distance_lowpass_;
	std::vector<float> filtered_mono_;
	std::vector<std::vector<float>> planar_output_;
};

bool EncodeMonoToAmbisonicsFoa(
	const float* input,
	size_t frames,
	const SpatialCoordinate& coordinate,
	float* interleaved_foa_output);

bool DecodeAmbisonicsFoaToStereo(
	const float* interleaved_foa_input,
	size_t frames,
	float* interleaved_stereo_output);

bool DownmixSurroundToStereo(
	const std::vector<std::vector<float>>& surround_channels,
	PanoramaOutputMode surround_mode,
	float* interleaved_stereo_output);

}  // namespace XER::Audio::Spatial
