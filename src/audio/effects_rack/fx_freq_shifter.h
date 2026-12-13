#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Frequency shifter in the class of the classic Bode/Moog units (and
// the Frequency Shifter in Ableton/Cubase): unlike a pitch shifter it
// translates the ENTIRE spectrum by a constant number of hertz, so
// harmonic relationships turn inharmonic — metallic, bell-like timbres
// at small shifts, alien textures at large ones.
//
// Implementation: single-sideband modulation. The input is split into a
// Hilbert pair (in-phase and quadrature components, approximated by the
// textbook allpass lattice pair whose phase tracks 90 degrees across the
// audio band), then multiplied by quadrature oscillators and summed:
//   out = I*cos(wt) - Q*sin(wt)   (upper sideband)
// The lower sideband falls out by sign flip.
class FxFreqShifter {
public:
	FxFreqShifter();
	~FxFreqShifter();

	bool Initialize(float sample_rate);

	void SetShiftHz(float hz);    // signed — negative shifts downward
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	// One stage of the Hilbert allpass lattice: y = a*x_in - state form.
	struct Allpass1Pole {
		float a = 0.0f;
		float x1 = 0.0f, y1 = 0.0f;
		float Process(float x) {
			const float y = a * x + x1 - a * y1;
			x1 = x;
			y1 = y;
			return y;
		}
		void Reset() { x1 = y1 = 0.0f; }
	};

	float sample_rate_ = 48000.0f;
	float shift_hz_ = 100.0f;
	float mix_ = 1.0f;
	double phase_ = 0.0;

	// Two allpass chains whose outputs approximate a 90-degree phase
	// split. 4 stages per branch is the standard compromise.
	static constexpr int kStages = 4;
	Allpass1Pole chain_i_[kStages];
	Allpass1Pole chain_q_[kStages];

	void ConfigureLattice();
};

}  // namespace XER::Audio::FX
