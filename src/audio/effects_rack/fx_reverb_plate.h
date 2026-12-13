#pragma once

#include <array>
#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Plate reverb after Dattorro's 1997 "Effect Design, Part 1" — the
// topology behind the classic digital plate sounds (and the reference
// design most algorithmic-reverb plugins still descend from). It is a
// structural upgrade over the Schroeder comb+allpass network: instead
// of parallel one-shot combs, the energy circulates in a figure-of-eight
// tank loop with internal diffusion and damping, which is what produces
// the dense, exponentially decaying tail plates are known for.
//
// Structure per the paper:
//   input -> pre-delay -> input diffusion (4 series allpasses)
//         -> tank: two cross-coupled delay loops, each with a modulated
//            allpass (kills metallic ringing), a damping low-pass in the
//            feedback path (frequency-dependent decay time), and a fixed
//            allpass for further diffusion
//         -> output taps summed per the paper's stereo matrix.
class FxReverbPlate {
public:
	FxReverbPlate();
	~FxReverbPlate();

	bool Initialize(float sample_rate);

	void SetDecayTime(float seconds);     // tail length
	void SetDampingHz(float hz);          // high-frequency loss in the tank
	void SetPredelayMs(float ms);
	void SetDiffusion(float amount);      // 0..1 allpass feed coefficients
	void SetModulationDepth(float depth); // allpass modulation 0..1
	void SetMix(float wet);

	// Interleaved stereo in/out.
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	// Feedback/feedforward allpass cell on top of the project delay line.
	struct AllpassCell {
		DSP::CircularDelayLine line;
		float coeff = 0.5f;
		size_t nominal_delay = 1;
		float Process(float x, float delay_samples);
		void Init(size_t samples, float g);
	};

	float sample_rate_ = 48000.0f;
	float decay_ = 0.5f;              // tank feedback gain
	float damping_hz_ = 6000.0f;
	float diffusion_ = 0.7f;
	float mod_depth_ = 0.5f;
	float predelay_samples_ = 0.0f;
	float mix_ = 0.35f;

	DSP::CircularDelayLine predelay_;
	std::array<AllpassCell, 4> input_diffusers_{};

	// Tank: left and right loops. Each has a modulated allpass, a long
	// delay with damping, a fixed allpass and a second delay.
	AllpassCell tank_ap_l1_, tank_ap_l2_, tank_ap_r1_, tank_ap_r2_;
	DSP::CircularDelayLine tank_delay_l1_, tank_delay_l2_, tank_delay_r1_, tank_delay_r2_;
	float damp_state_l1_ = 0.0f, damp_state_l2_ = 0.0f;
	float damp_state_r1_ = 0.0f, damp_state_r2_ = 0.0f;
	float damp_coeff_ = 0.0f;
	float tank_l_ = 0.0f, tank_r_ = 0.0f;  // loop outputs carried across samples

	double mod_phase_ = 0.0;
	bool initialized_ = false;
};

}  // namespace XER::Audio::FX
