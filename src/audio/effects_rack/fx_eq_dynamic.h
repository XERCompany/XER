#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Dynamic EQ band in the class of TDR Nova / Pro-Q 3 dynamic bands /
// the Waves F6: a parametric band whose gain is not static but driven
// by the envelope of the band's own content. Harshness at 3 kHz gets
// tamed only when it actually appears — a static cut at the same
// frequency would dull the material permanently, which is the entire
// reason the class exists. The band is extracted with the project
// band-pass primitive and re-injected with a dynamically computed
// scale; cut AND boost modes both supported, plus an external-sidechain
// flavour where the envelope follows a different signal (fed through
// ProcessBlockSidechain).
class FxEqDynamic {
public:
	enum class Mode {
		// Band gain is reduced when band energy exceeds the threshold —
		// de-harsh, de-boom, dynamic resonance taming.
		CUT,
		// Band gain is boosted when band energy exceeds the threshold —
		// presence that appears only when the source opens up.
		BOOST
	};

	FxEqDynamic();
	~FxEqDynamic();

	bool Initialize(float sample_rate);

	void SetFrequencyHz(float hz);
	void SetQ(float q);
	// Band level at which dynamics engage.
	void SetThresholdDb(float db);
	// Maximum dynamic gain swing in dB, positive number; direction is
	// set by the mode.
	void SetRangeDb(float db);
	void SetAttackMs(float ms);
	void SetReleaseMs(float ms);
	void SetMode(Mode mode);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float freq_hz_ = 3000.0f;
	float q_ = 1.4f;
	float threshold_db_ = -24.0f;
	float range_db_ = 6.0f;
	float attack_ms_ = 5.0f;
	float release_ms_ = 80.0f;
	Mode mode_ = Mode::CUT;

	// Analysis and injection share one configured band-pass primitive
	// pair: analysis reads band energy, injection re-adds the scaled
	// band content. Two instances because each carries stream state.
	DSP::BiquadProcessor analysis_bp_;
	DSP::BiquadProcessor injection_bp_;
	float configured_freq_ = -1.0f;
	float configured_q_ = -1.0f;

	float env_ = 0.0f;
	float gain_smooth_ = 1.0f;
};

}  // namespace XER::Audio::FX
