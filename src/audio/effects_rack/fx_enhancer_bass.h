#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Psychoacoustic bass enhancer in the class of MaxxBass / Rbass /
// Ozone Low End: small loudspeakers and headphones physically cannot
// reproduce the lowest octave, but the ear reconstructs the missing
// fundamental when the harmonic series above it is present (the
// "missing fundamental" illusion, documented in psychoacoustics since
// Terhardt). The unit extracts the low band, generates a controlled
// set of harmonics from it, high-passes those so no energy is added to
// the already-overloaded low end, and blends them back. The perceived
// bass extends well below the speaker cutoff while the actual low-band
// level — and therefore headroom — can even be reduced.
class FxEnhancerBass {
public:
	FxEnhancerBass();
	~FxEnhancerBass();

	bool Initialize(float sample_rate);

	// Low band extraction corner, 40..150 Hz. Everything below is what
	// gets translated into harmonics.
	void SetCrossoverHz(float hz);
	// Saturation drive of the harmonic generator, 0..1.
	void SetDrive(float drive);
	// Level of the generated harmonics in the blend, 0..1.
	void SetHarmonicsLevel(float level);
	// Optional attenuation of the original deep bass, 0..1 — trading
	// real low end for headroom is the intended use on small speakers.
	void SetOriginalBassLevel(float level);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float crossover_hz_ = 90.0f;
	float drive_ = 0.5f;
	float harmonics_level_ = 0.5f;
	float original_bass_level_ = 1.0f;

	// Band extraction/injection chain, all on project biquad primitives:
	// low-pass pulls the low band out, high-pass keeps generated
	// harmonics from re-entering the low octaves.
	DSP::BiquadProcessor extract_lp_;
	DSP::BiquadProcessor harmonics_hp_;
	float crossover_configured_ = -1.0f;
};

}  // namespace XER::Audio::FX
