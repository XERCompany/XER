#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"
#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Stereo echo/delay in the class of the standard VST echo units
// (EchoBoy, FabFilter Timeless, Waves H-Delay): a pair of feedback delay
// lines with independent times, feedback amount, damping filters inside
// the feedback loop, ping-pong panning and dry/wet mix.
//
// The damping filters matter more than the delay line itself for the
// musical character: every classic echo unit colors the repeats because
// the feedback path is never linear. Here the loop carries a low-pass
// plus a high-pass biquad (project DSP primitives), matching how tape
// and bucket-brigade echoes darken and thin out over repeats.
class FxDelayEcho {
public:
	FxDelayEcho();
	~FxDelayEcho();

	bool Initialize(float sample_rate, float max_delay_seconds = 4.0f);

	void SetDelayTimeMs(int channel, float time_ms);
	void SetFeedback(float feedback);          // 0..~0.99 of the loop gain
	void SetPingPong(bool enabled);            // cross-inject repeats L<->R
	void SetDampingLowpassHz(float hz);        // loop high-frequency loss
	void SetDampingHighpassHz(float hz);       // loop low-frequency loss
	void SetMix(float wet);                    // 0 dry .. 1 wet
	void SetStereoSpread(float spread);        // 0 mono .. 1 full independent

	// input/output are interleaved stereo (2 channels).
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	void UpdateFilterCoeffs();

	float sample_rate_ = 48000.0f;
	DSP::CircularDelayLine line_l_;
	DSP::CircularDelayLine line_r_;
	DSP::BiquadProcessor lp_l_;
	DSP::BiquadProcessor lp_r_;
	DSP::BiquadProcessor hp_l_;
	DSP::BiquadProcessor hp_r_;
	float delay_samples_l_ = 0.0f;
	float delay_samples_r_ = 0.0f;
	float last_read_l_ = 0.0f;
	float last_read_r_ = 0.0f;
	float feedback_ = 0.35f;
	float mix_ = 0.3f;
	float spread_ = 1.0f;
	bool ping_pong_ = false;
	float lp_hz_ = 6000.0f;
	float hp_hz_ = 120.0f;
};

}  // namespace XER::Audio::FX
