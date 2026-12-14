#pragma once

#include "../dsp_algorithms/dsp_oversampler.h"
#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Harmonic exciter in the class of the Aphex Aural Exciter / Ozone
// Exciter / Waves Vitamin: generate harmonics from a high-passed copy of
// the signal and blend them back, adding presence and clarity without
// raising the overall level the way EQ boost would.
//
// Signal path per the classic designs:
//   input → high-pass (the exciter band, typ. 3-6 kHz up)
//         → soft nonlinearity (generates the harmonics)
//         → level-matched blend back into the dry path.
// The order matters: saturating only the band keeps bass and mids clean,
// which is exactly why exciters sound "airy" rather than distorted.
class FxExciterHarmonic {
public:
	FxExciterHarmonic();
	~FxExciterHarmonic();

	bool Initialize(float sample_rate);

	void SetHighpassHz(float hz);      // bottom of the exciter band
	void SetDrive(float drive);        // harmonic generation amount
	void SetHarmonicsBlend(float even_amount);  // 0 odd-only .. 1 even-rich
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	DSP::Oversampler oversampler_;
	bool oversampler_ready_ = false;
	float sample_rate_ = 48000.0f;
	float hp_hz_ = 4000.0f;
	float drive_ = 2.0f;
	float even_blend_ = 0.3f;
	float mix_ = 0.5f;

	DSP::BiquadProcessor highpass_;

	void UpdateFilter();
};

}  // namespace XER::Audio::FX
