#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// De-esser in the class of FabFilter Pro-DS / Waves Renaissance DeEsser:
// a frequency-selective compressor that acts only when the sibilant band
// energy dominates the spectrum.
//
// Topology: split the input with a band-pass tuned to the sibilant region
// (typ. 4-10 kHz), measure its short-term energy against the broadband
// energy, and when the ratio exceeds the threshold apply gain reduction
// either broadband (classic mode) or only to the sibilant band (split
// mode — much more transparent, the mode modern de-essers default to).
class FxDynamicsDeesser {
public:
	enum class Mode {
		BROADBAND,
		SPLIT_BAND
	};

	FxDynamicsDeesser();
	~FxDynamicsDeesser();

	bool Initialize(float sample_rate);

	void SetCenterHz(float hz);          // sibilant band center
	void SetThresholdDb(float db);       // ratio threshold vs broadband
	void SetRatio(float ratio);          // reduction strength
	void SetRangeDb(float max_reduction_db);
	void SetMode(Mode mode);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float center_hz_ = 6000.0f;
	float threshold_db_ = -20.0f;
	float ratio_ = 4.0f;
	float range_db_ = 24.0f;
	Mode mode_ = Mode::SPLIT_BAND;
	float mix_ = 1.0f;

	// Band-pass state (biquad bandpass tuned to center_hz_).
	float bp_b0_ = 0.0f, bp_b2_ = 0.0f, bp_a1_ = 0.0f, bp_a2_ = 0.0f;
	float bp_x1_ = 0.0f, bp_x2_ = 0.0f, bp_y1_ = 0.0f, bp_y2_ = 0.0f;

	float env_band_ = 0.0f;
	float env_full_ = 0.0f;
	float gain_db_ = 0.0f;

	void UpdateBandpass();
};

}  // namespace XER::Audio::FX
