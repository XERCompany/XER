#pragma once

#include "../dsp_algorithms/dsp_oversampler.h"
#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Tape/analog-style saturation in the class of Decapitator / Saturn /
// Waves J37: pre-emphasis drive into a saturating nonlinearity followed
// by output trim, plus the two ingredients that separate "tape" from a
// plain waveshaper:
//
//   1. Asymmetry — real tape and transformer stages clip unevenly,
//      generating even harmonics. Modeled by offsetting the shaper input.
//   2. Hysteresis memory — magnetization depends on history, not just the
//      instantaneous sample. Modeled with the classic one-pole memory
//      element in the shaper's drive path, which softens transients the
//      way tape does instead of clipping them hard.
//
// Plus a switchable shaper law: SOFT (tanh — smooth tape), HARD (a
// brickwall-ish cubic for aggressive drive), WARM (arctan — round and
// even-harmonic-rich when combined with asymmetry).
class FxSaturationTape {
public:
	enum class ShaperLaw {
		SOFT,
		HARD,
		WARM
	};

	FxSaturationTape();
	~FxSaturationTape();

	bool Initialize(float sample_rate);

	void SetDrive(float drive);            // 1 clean .. ~20 heavy
	void SetAsymmetry(float asymmetry);    // -1 .. 1, even-harmonic bias
	void SetHysteresis(float amount);      // 0 memory-less .. 1 full memory
	void SetLaw(ShaperLaw law);
	void SetOutputGainDb(float gain_db);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float Shape(float x) const;

	float sample_rate_ = 48000.0f;
	float drive_ = 2.0f;
	float asymmetry_ = 0.0f;
	float hysteresis_ = 0.3f;
	ShaperLaw law_ = ShaperLaw::SOFT;
	float output_gain_ = 1.0f;
	float mix_ = 1.0f;
	float memory_state_ = 0.0f;
	DSP::Oversampler oversampler_;
	bool oversampler_ready_ = false;
	float memory_coeff_ = 0.0f;
};

}  // namespace XER::Audio::FX
