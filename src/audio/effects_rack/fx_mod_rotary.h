#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Rotary speaker (Leslie) simulation in the class of the classic organ
// cabinets and their plugin emulations (Native Instruments B4, GSi
// VB3): the horn's rotation produces three coupled effects —
//
//   1. Doppler pitch shift: the source moves toward/away from the
//      listener, modeled as a sinusoidally modulated delay line.
//   2. Amplitude modulation: the horn's directivity beams the sound,
//      modeled as amplitude modulation at the rotation rate.
//   3. Stereo width: in a stereo mic setup the two mics pick the
//      modulation anti-phase.
//
// The slow/fast speed switch of the hardware (with its characteristic
// acceleration/deceleration ramps) is the soul of the effect, so the
// rotation rate itself slews instead of jumping.
class FxModRotary {
public:
	FxModRotary();
	~FxModRotary();

	bool Initialize(float sample_rate);

	void SetSpeedHz(float hz);        // target rotation rate (slow ~0.8, fast ~6.8)
	void SetDepth(float depth);       // 0..1 — doppler+AM amount
	void SetStereoWidth(float width); // mic separation
	void SetMix(float wet);

	// Interleaved stereo in/out.
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float target_rate_hz_ = 0.8f;
	float current_rate_hz_ = 0.8f;
	float depth_ = 0.7f;
	float width_ = 1.0f;
	float mix_ = 1.0f;
	double phase_ = 0.0;

	// Doppler delays, one per virtual mic — project primitive.
	DSP::CircularDelayLine doppler_l_;
	DSP::CircularDelayLine doppler_r_;
};

}  // namespace XER::Audio::FX
