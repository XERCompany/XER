#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Channel vocoder in the class of the classic analog units (Vocoder
// Plus, Sennheiser VSM-201 lineage) and their plugin descendants: the
// spectrum of a modulator signal (typically voice) is imprinted onto a
// carrier signal (typically a synth or noise source).
//
// Topology per the originals: both signals pass parallel band-pass
// filterbanks spaced logarithmically. Each analysis band is envelope-
// followed; the envelope then scales the corresponding carrier band.
// Bands sum to the output. 16 bands is the historical sweet spot —
// intelligible speech without the cost of the 32-band studio units.
class FxVocoder {
public:
	FxVocoder();
	~FxVocoder();

	bool Initialize(float sample_rate, int band_count = 16);

	void SetBandCount(int count);
	void SetRangeHz(float low_hz, float high_hz);
	void SetEnvelopeSpeedMs(float attack_ms, float release_ms);
	void SetMix(float wet);

	// modulator: the analyzed signal (voice). carrier: the shaped signal
	// (synth). Both mono; output mono.
	bool ProcessBlock(const float* modulator, const float* carrier,
		size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	struct Band {
		DSP::BiquadProcessor analysis;
		DSP::BiquadProcessor synthesis;
		float envelope = 0.0f;
		float center_hz = 0.0f;
	};

	float sample_rate_ = 48000.0f;
	float low_hz_ = 100.0f;
	float high_hz_ = 8000.0f;
	float attack_ms_ = 3.0f;
	float release_ms_ = 40.0f;
	float mix_ = 1.0f;
	std::vector<Band> bands_;

	void ConfigureBands();
};

}  // namespace XER::Audio::FX
