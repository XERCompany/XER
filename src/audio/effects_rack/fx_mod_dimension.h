#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Dimension-style chorus in the class of the Roland Dimension D / CE-2w
// and their plugin models (the "subtle ensemble widening" rack units):
// unlike the obvious detune of a classic chorus, the dimension trick is
// heavy low-pass filtering of the LFO itself — the modulation rate is
// slow and its waveform edges are smoothed away, so the pitch wobble
// stays below conscious detection while the stereo field still
// decorrelates. Two modulated delay lines in anti-phase spread the
// field. Intensity selects among deeper/warmer presets rather than a
// continuous depth knob, faithful to the hardware's button matrix.
class FxModDimension {
public:
	FxModDimension();
	~FxModDimension();

	bool Initialize(float sample_rate);

	// Hardware-style intensity 1..4: deeper modulation depth and slower
	// rate per step, matching the button matrix feel.
	void SetIntensity(int intensity);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	int intensity_ = 2;
	float mix_ = 1.0f;

	// Project delay primitives, cubic reads for smooth fractional
	// modulation.
	DSP::CircularDelayLine line_l_;
	DSP::CircularDelayLine line_r_;
	// Smoothed (filtered) LFO state — the dimension character IS the
	// filter on the modulation waveform: two cascaded one-poles per
	// side round the triangle into a near-sine with soft turning points.
	double lfo_phase_ = 0.0;
	float smooth_l_1_ = 0.0f, smooth_l_2_ = 0.0f;
	float smooth_r_1_ = 0.0f, smooth_r_2_ = 0.0f;
};

}  // namespace XER::Audio::FX
