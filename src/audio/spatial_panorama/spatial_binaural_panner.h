#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"
#include "audio/dsp_algorithms/dsp_delay_line_circular.h"
#include "audio/effects_rack/fx_reverb_algorithmic.h"
#include "spatial_depth_map.h"
#include "spatial_hrtf_model.h"

namespace XER::Audio::Spatial {

// Realtime mono-source binaural panner. It combines fractional ITD delays,
// direction-dependent ILD/head shadow filtering, pinna/rear spectral cues,
// inverse-distance depth mapping, early reflections and late room send.
class BinauralPanner {
public:
	BinauralPanner();

	bool Prepare(float sample_rate, size_t max_block_frames);
	void SetCoordinate(const SpatialCoordinate& coordinate);
	void SetDepthMap(const DepthMap& depth_map);
	void SetHeadRadius(float head_radius_m);
	void SetRoomSize(float room_size);
	void SetExternalization(float amount);
	void Reset();

	bool ProcessBlock(const float* input, size_t frames, float* left_output, float* right_output);
	std::string GetReport() const;

private:
	// Previous-block HRTF cue values for click-free parameter ramps.
	float prev_left_delay_ = 0.0f;
	float prev_right_delay_ = 0.0f;
	float prev_left_gain_ = 1.0f;
	float prev_right_gain_ = 1.0f;
	float sample_rate_ = 48000.0f;
	size_t max_block_frames_ = 0;
	SpatialCoordinate coordinate_;
	DepthMap depth_map_;
	HrtfDirectionalModel hrtf_;
	float room_size_ = 0.55f;
	float externalization_ = 0.75f;

	XER::Audio::DSP::CircularDelayLine left_itd_;
	XER::Audio::DSP::CircularDelayLine right_itd_;
	XER::Audio::DSP::BiquadProcessor left_lowpass_;
	XER::Audio::DSP::BiquadProcessor right_lowpass_;
	XER::Audio::DSP::BiquadProcessor left_pinna_notch_;
	XER::Audio::DSP::BiquadProcessor right_pinna_notch_;
	XER::Audio::FX::ReverbAlgorithmic left_room_;
	XER::Audio::FX::ReverbAlgorithmic right_room_;

	std::vector<float> left_reverb_input_;
	std::vector<float> right_reverb_input_;
	std::vector<float> left_reverb_output_;
	std::vector<float> right_reverb_output_;
};

}  // namespace XER::Audio::Spatial
