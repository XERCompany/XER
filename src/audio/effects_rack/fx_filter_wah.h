#pragma once

#include "../dsp_algorithms/dsp_filter_svf_tpt.h"

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Wah/filter-sweep effect in the class of the classic Crybaby-style
// pedals and auto-wah units: a resonant band-pass/low-pass filter whose
// center frequency is driven either manually (pedal position), by an
// LFO, or by the input envelope (auto-wah).
//
// The filter is a state-variable filter — the topology of the analog
// originals and the right choice for audio-rate sweeps: unlike a biquad,
// the SVF stays stable and correctly tuned when the cutoff moves every
// sample.
class FxFilterWah {
public:
	enum class Drive {
		MANUAL,
		LFO,
		ENVELOPE
	};

	FxFilterWah();
	~FxFilterWah();

	bool Initialize(float sample_rate);

	void SetDrive(Drive drive);
	void SetPedalPosition(float pos);    // 0 heel .. 1 toe (MANUAL)
	void SetLfoRateHz(float hz);         // LFO mode sweep rate
	void SetEnvelopeSensitivity(float sens);  // 0..1 ENVELOPE response
	void SetResonance(float resonance);  // 0..1 — the vocal 'wah' peak
	void SetRangeHz(float low_hz, float high_hz);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	Drive drive_ = Drive::ENVELOPE;
	float pedal_ = 0.5f;
	float lfo_hz_ = 1.5f;
	float sensitivity_ = 0.5f;
	float resonance_ = 0.6f;
	float low_hz_ = 300.0f;
	float high_hz_ = 2500.0f;
	float mix_ = 1.0f;

	// TPT state-variable filter — correct tuning and stability under
	// per-sample cutoff modulation (see dsp_filter_svf_tpt.h).
	DSP::TptStateVariableFilter svf_;

	double lfo_phase_ = 0.0;
	float env_ = 0.0f;
};

}  // namespace XER::Audio::FX
