#pragma once

// Wave-domain diode clipper — the exact wave digital nonlinearity of
// the anti-parallel diode pair found at the heart of classic guitar
// distortion pedals (Tube Screamer, RAT, MXR).
//
// Unlike tanh/arctan waveshapers — which are chosen for qualitative
// similarity — this is the closed-form physical solution of the
// Shockley diode equation in the wave digital domain, derived by
// Bernardini, Werner, Sarti and Smith (2016):
//
//   b = sgn(a) · [|a| + 2R·Is − 2nVt·W( (R·Is)/(nVt) · exp((R·Is+|a|)/(nVt)) )]
//
// where a is the incident wave, b the reflected wave, W the Lambert
// function, Is the saturation current, nVt the thermal voltage times
// emission coefficient, R the port resistance. The difference between
// this and a fitted tanh is audible: correct soft knee onset, correct
// compression of loud signals, physically exact harmonic decay.

#include <cstddef>
#include <string>

#include "../dsp_algorithms/dsp_oversampler.h"

namespace XER::Audio::FX {

class FxDistortionWdf {
public:
	FxDistortionWdf();
	~FxDistortionWdf();

	bool Initialize(float sample_rate);

	// Physical parameters. saturation current in amperes (1N4148: ~2.5nA),
	// emission coefficient 1-2 (1N4148: ~1.9), port resistance ohms.
	void SetSaturationCurrent(float is);
	void SetEmissionCoefficient(float n);
	void SetPortResistance(float ohms);
	// Input drive scaling before the wave domain — the pickup voltage.
	void SetDrive(float drive);
	void SetMix(float wet);
	void SetOutputGain(float gain);
	void SetOversampling(bool enabled);

	float GetLatencySamples() const;
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();
	std::string GetReport() const;

private:
	// The wave-domain nonlinearity evaluated once per (os) sample.
	float WaveDiode(float a) const;

	float sample_rate_ = 48000.0f;
	float is_ = 2.52e-9f;      // 1N4148 saturation current, amperes
	float nvt_ = 0.02585f * 1.9f;  // kT/q at 300K times emission coefficient
	float port_r_ = 1000.0f;   // series port resistance, ohms
	float drive_ = 4.0f;
	float mix_ = 1.0f;
	float output_gain_ = 0.7f;

	// Precomputed scattering constants (derived in SetParametersDirty).
	float r_is_ = 0.0f;
	float two_r_is_ = 0.0f;
	float two_nvt_ = 0.0f;
	float inv_nvt_ = 0.0f;
	float log_r_is_over_nvt_ = 0.0f;
	void UpdateConstants();

	DSP::Oversampler oversampler_;
	bool oversampler_ready_ = false;
	bool oversampling_enabled_ = true;
};

} // namespace XER::Audio::FX
