#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Passive program EQ in the Pultec EQP-1A class — the most copied
// equalizer topology in recording history. Two design facts define its
// sound and both are modeled:
//
//  1. The low band offers INDEPENDENT boost and attenuation at the same
//     frequency, and the passive network makes the two curves differ in
//     shape — boosting and attenuating simultaneously does not cancel,
//     it carves the famous resonant shelf that tightens kick and bass
//     while adding weight. Linear superposition says cancel; the
//     network says otherwise, because boost and cut networks load each
//     other. The model captures this with asymmetric shelf shapes and a
//     cross-coupling term.
//  2. The valve makeup stage after the passive network contributes
//     gentle even-order saturation — passive EQs lose level by
//     construction and the recovery amplifier is part of the tone.
//
// High band: boost with adjustable bandwidth at selectable frequencies,
// separate attenuation shelf at the top end.
class FxEqPultec {
public:
	FxEqPultec();
	~FxEqPultec();

	bool Initialize(float sample_rate);

	// Low frequency selection in Hz — hardware steps are 20/30/60/100,
	// continuous here within that range.
	void SetLowFreqHz(float hz);
	// Low boost and attenuation, both 0..1 — the interaction IS the
	// sound, see the class comment.
	void SetLowBoost(float amount);
	void SetLowAtten(float amount);
	// High boost frequency 3..16 kHz, gain 0..1, bandwidth (inverse Q).
	void SetHighBoostFreqHz(float hz);
	void SetHighBoost(float amount);
	void SetHighBandwidth(float bandwidth);
	// High attenuation shelf frequency 5/10/20 kHz class.
	void SetHighAttenFreqHz(float hz);
	void SetHighAtten(float amount);
	// Valve makeup stage saturation.
	void SetOutputColor(float amount);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	void Reconfigure();

	float sample_rate_ = 48000.0f;
	float low_freq_hz_ = 60.0f;
	float low_boost_ = 0.0f;
	float low_atten_ = 0.0f;
	float high_boost_freq_hz_ = 8000.0f;
	float high_boost_ = 0.0f;
	float high_bandwidth_ = 0.5f;
	float high_atten_freq_hz_ = 10000.0f;
	float high_atten_ = 0.0f;
	float output_color_ = 0.3f;

	// Filter chain on project biquads. Low shelf boost and low shelf cut
	// are separate sections because their shapes differ in the passive
	// network; high boost is a band extraction re-injected (the biquad
	// primitive set has no peaking type, band re-injection is the
	// correct construction); high atten is a high shelf-cut built from
	// low-pass plus subtraction.
	DSP::BiquadProcessor low_boost_shelf_lp_;
	DSP::BiquadProcessor low_atten_lp_;
	DSP::BiquadProcessor high_boost_bp_;
	DSP::BiquadProcessor high_atten_lp_;
	bool configured_ = false;
};

}  // namespace XER::Audio::FX
