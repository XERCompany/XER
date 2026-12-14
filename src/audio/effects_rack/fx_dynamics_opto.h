#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Opto compressor in the LA-2A class: gain reduction through a
// light-dependent resistor cell whose defining character is MEMORY —
// the cell responds fast to the first transient but recovers slowly
// after sustained compression, because the photoresistor stays
// "charged". The two-stage release (fast partial recovery in the first
// tens of milliseconds, then a long tail of seconds after deep or
// sustained reduction) is the documented behavior of the T4B cell and
// the reason opto compression sits so transparently on vocals. Fixed
// soft-knee behavior and gentle ratio complete the signature: it is
// the anti-surgical compressor, everything happens at the boundary of
// audibility.
class FxDynamicsOpto {
public:
	FxDynamicsOpto();
	~FxDynamicsOpto();

	bool Initialize(float sample_rate);

	// Peak reduction amount, 0..1 — the hardware's single big knob,
	// threshold is implicit (fixed, low).
	void SetPeakReduction(float amount);
	// Output gain compensation, dB.
	void SetGainDb(float db);
	// Hardware-style emphasis: 0 = flat (compress mode), 1 = limiter-ish
	// tighter ratio.
	void SetLimitCompress(float v);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float peak_reduction_ = 0.5f;
	float gain_db_ = 0.0f;
	float limit_compress_ = 0.0f;

	// Cell state: current conductance (gain reduction amount) and the
	// memory charge that slows recovery after sustained reduction.
	float cell_gr_ = 0.0f;
	float cell_memory_ = 0.0f;
	float env_ = 0.0f;
};

}  // namespace XER::Audio::FX
