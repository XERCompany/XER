#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Tape echo in the class of the hardware tape-loop units and their
// plugin models (EchoBoy tape mode, Waves J37-style echo, RE-201
// emulations): a modulated delay line whose read head drifts with the
// mechanical imperfections of the tape transport — slow wow (the
// capstan), faster flutter (the pinch roller) — plus tape saturation
// and progressive high-frequency loss inside the feedback loop, so
// each repeat comes back darker and more compressed than the last.
// Feedback above 1.0 self-oscillates exactly like the hardware, and the
// wow/flutter amounts follow the machine scaling: more wear, more drift.
class FxDelayTape {
public:
	FxDelayTape();
	~FxDelayTape();

	bool Initialize(float sample_rate);

	void SetDelayMs(float ms);
	// Loop gain; allowed past 1.0 for self-oscillation, clamped at 1.2
	// so runaway stays musical instead of digital overflow.
	void SetFeedback(float feedback);
	// Tape saturation amount inside the loop, 0..1.
	void SetSaturation(float amount);
	// Wow: slow drift, period ~1 s, depth in cents of pitch wobble.
	void SetWow(float depth);
	// Flutter: fast drift, period ~100 ms.
	void SetFlutter(float depth);
	// Loop high-frequency loss, 0..1 — tape age.
	void SetAge(float age);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float delay_ms_ = 300.0f;
	float feedback_ = 0.45f;
	float saturation_ = 0.4f;
	float wow_ = 0.3f;
	float flutter_ = 0.2f;
	float age_ = 0.3f;
	float mix_ = 1.0f;

	// Project circular delay primitive with cubic reads — modulation
	// needs fractional-sample fidelity.
	DSP::CircularDelayLine line_;
	// Loop darkening: one-pole low-pass, coefficient from age.
	float loop_lp_state_ = 0.0f;
	// Modulation phases.
	double wow_phase_ = 0.0;
	double flutter_phase_ = 0.0;
	// Feedback uses the previous sample read — one extra sample of loop
	// latency, the standard formulation documented in fx_delay_echo.
	float last_read_ = 0.0f;
};

}  // namespace XER::Audio::FX
