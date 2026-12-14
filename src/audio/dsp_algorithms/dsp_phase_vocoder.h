#pragma once

// Phase vocoder time-stretcher with identity phase locking
// (Laroche & Dolson 1999).
//
// Offline whole-buffer time stretch: changes duration without changing
// pitch. Analysis frames advance by Ha, synthesis frames by Hs, the
// ratio Hs/Ha is the stretch factor.
//
// The naive phase vocoder treats every bin as an independent oscillator,
// decorrelating the phases of bins belonging to the same partial — the
// classic "phasiness", a reverberant smearing most audible on transients.
// Identity phase locking (Laroche & Dolson) restores quality: only
// spectral PEAK bins propagate phase by the standard frequency/phase
// advance relation; bins in each peak's region of influence copy the
// ANALYSIS phase differences, so partials stay coherent.

#include <cstddef>
#include <vector>
#include <memory>

#include "dsp_fft_engine.h"

namespace XER::Audio::DSP {

class PhaseVocoder {
public:
	PhaseVocoder();
	~PhaseVocoder();

	// fft_size: 1024-4096 typical (2048 default-quality).
	bool Initialize(float sample_rate, int fft_size);

	// Stretch `count` mono samples into `output`, whose length must be
	// OutputLengthFor(count, factor). factor 1.0 is unity.
	size_t OutputLengthFor(size_t input_count, float factor) const;
	bool Process(const float* input, size_t count, float factor, float* output);

private:
	float sample_rate_ = 48000.0f;
	int n_ = 2048;
	std::unique_ptr<FFTEngine> fft_;
	std::vector<float> window_;
	// Scratch state, allocated once — no per-call allocation.
	std::vector<float> frame_;
	std::vector<float> ana_phase_;
	std::vector<float> syn_phase_;
	std::vector<float> mag_prev_;
	std::vector<float> window_norm_;
};

} // namespace XER::Audio::DSP
