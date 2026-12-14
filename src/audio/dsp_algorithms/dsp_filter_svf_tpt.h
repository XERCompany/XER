#pragma once

// Topology-preserving transform (TPT / zero-delay-feedback) state
// variable filter, after Zavalishin ("The Art of VA Filter Design")
// and Andrew Simper's circuit-equivalent derivation.
//
// Why this matters next to the direct-form biquad: the filter keeps
// the analog prototype's integrator topology intact and solves the
// delay-free feedback loops algebraically per sample. Consequences in
// practice: the resonance peak stays correct as cutoff approaches
// Nyquist, cutoff/resonance can be modulated per sample without
// instability or zipper noise, and the filter provides simultaneous
// lowpass / highpass / bandpass outputs from the same state — which is
// what a Wah, a synth filter or an analog-modeled EQ actually is.
//
// RT contract: all processing allocation-free and lock-free.
// Configure/SetCutoff/SetResonance are cheap enough to call per block
// from the audio thread.

namespace XER::Audio::DSP {

class TptStateVariableFilter {
public:
	TptStateVariableFilter();
	~TptStateVariableFilter();

	// sample_rate: host rate. cutoff_hz clamped to [10, sr*0.49].
	bool Configure(float sample_rate, float cutoff_hz, float resonance_q);

	// Per-parameter modulation entry points; cheap enough for per-block
	// updates from the audio thread.
	void SetCutoff(float cutoff_hz);
	void SetResonance(float resonance_q);

	// Processes one sample; writes the simultaneous outputs. Any
	// output pointer may be nullptr if unused.
	void ProcessSample(float input, float* lowpass, float* bandpass,
	                   float* highpass);

	// Convenience single-output helpers.
	float ProcessLowpass(float input);
	float ProcessBandpass(float input);
	float ProcessHighpass(float input);

	// Notch = lowpass + highpass of the same state.
	float ProcessNotch(float input);

	void Reset();

private:
	float sample_rate_ = 48000.0f;
	float cutoff_hz_ = 1000.0f;
	float q_ = 0.707f;
	// g = tan(pi * cutoff / sr) — the trapezoidal integrator gain with
	// frequency pre-warping, so the cutoff lands exactly on the analog
	// prototype's frequency.
	float g_ = 0.0f;
	float integrator1_ = 0.0f;
	float integrator2_ = 0.0f;
	void UpdateCoefficients();
};

} // namespace XER::Audio::DSP
