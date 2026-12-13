#pragma once

#include <array>
#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Three-band compressor in the class of FabFilter Pro-MB / Ozone
// Dynamics / Waves C4: independent threshold/ratio/attack/release per
// band, split by Linkwitz-Riley crossover pairs.
//
// LR crossovers (cascaded Butterworth sections, low-pass + high-pass
// with squared magnitude responses) are the correct choice here because
// the bands sum back to flat: a naive one-pole split leaves a dip or a
// bump at every crossover frequency, and the sum error is audible as
// soon as band gains differ only slightly.
class FxDynamicsMultiband {
public:
	static constexpr int kBands = 3;

	FxDynamicsMultiband();
	~FxDynamicsMultiband();

	bool Initialize(float sample_rate);

	void SetCrossoverHz(float low_mid_hz, float mid_high_hz);
	void SetBandParams(int band, float threshold_db, float ratio,
		float attack_ms, float release_ms);
	void SetBandGainDb(int band, float gain_db);  // output trim per band
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	struct BandComp {
		float threshold_db = -18.0f;
		float ratio = 3.0f;
		float attack_ms = 10.0f;
		float release_ms = 100.0f;
		float gain_db = 0.0f;
		float envelope = 0.0f;
		float gain_smooth_db = 0.0f;
	};

	float sample_rate_ = 48000.0f;
	float mix_ = 1.0f;

	// LR2 crossovers: each branch cascades two Butterworth biquads.
	// The project BiquadProcessor with Q = 1/sqrt(2) IS the Butterworth
	// section — no hand-rolled coefficient math needed here.
	DSP::BiquadProcessor lm_lp_[2];
	DSP::BiquadProcessor lm_hp_[2];
	DSP::BiquadProcessor mh_lp_[2];
	DSP::BiquadProcessor mh_hp_[2];
	float lm_hz_ = 250.0f;
	float mh_hz_ = 4000.0f;

	std::array<BandComp, kBands> bands_{};

	void ConfigureCrossovers(float low_mid_hz, float mid_high_hz);
};

}  // namespace XER::Audio::FX
