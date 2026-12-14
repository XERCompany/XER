#pragma once

#include "../dsp_algorithms/dsp_oversampler.h"
#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Guitar amplifier simulation in the class of the amp-modeling plugins
// (without cab convolution — the existing convolution engine covers
// speaker cabinets with real impulse responses, which is how the serious
// modelers do it too).
//
// The amp portion per the modeling literature:
//   input -> preamp gain stages: cascaded soft-clipping with interstage
//     low-pass filtering (tube stages band-limit as they clip — skipping
//     the filtering is why naive waveshapers sound harsh and aliased)
//   -> tone stack: the classic passive FMV (Fender/Marshall/Vox-ish)
//     approximation as three interactive-ish shelving/peak bands
//   -> output level.
//
// Oversampling is essential: preamp nonlinearity at 1x rate folds
// harmonics back into the band as aliasing. The processor runs the
// nonlinear core at 4x with linear-phase-ish polyphase up/down.
class FxAmpGuitar {
public:
	FxAmpGuitar();
	~FxAmpGuitar();

	bool Initialize(float sample_rate);

	void SetGain(float gain);        // preamp drive 0..1
	void SetToneBass(float v);       // -1..1 shelving amounts
	void SetToneMid(float v);
	void SetToneTreble(float v);
	void SetPresence(float v);       // high-end power-amp sparkle -1..1
	void SetOutputLevel(float v);    // 0..1 master volume
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	// One nonlinear preamp stage: soft clip + interstage low-pass state.
	struct PreampStage {
		float lp_state = 0.0f;
		float Process(float x, float drive, float lp_coeff);
		void Reset() { lp_state = 0.0f; }
	};

	float sample_rate_ = 48000.0f;
	DSP::Oversampler oversampler_;
	bool oversampler_ready_ = false;
	float gain_ = 0.5f;
	float bass_ = 0.0f, mid_ = 0.0f, treble_ = 0.0f, presence_ = 0.0f;
	float output_level_ = 0.7f;
	float mix_ = 1.0f;

	static constexpr int kStages = 3;
	PreampStage stages_[kStages];

	// Tone stack sections — project biquads.
	DSP::BiquadProcessor bass_shelf_;
	DSP::BiquadProcessor mid_peak_;
	DSP::BiquadProcessor treble_shelf_;
	DSP::BiquadProcessor presence_peak_;

	// 4x oversampling anti-alias filters around the nonlinear core.
	DSP::BiquadProcessor aa_pre_;
	DSP::BiquadProcessor aa_post_;

	void ConfigureToneStack();
};

}  // namespace XER::Audio::FX
