#pragma once

// Spectral effects processor — the classic DAFX chapter-7 family on
// the project STFT infrastructure:
//
//   FREEZE — hold the magnitude spectrum of the moment the freeze
//     was engaged: the sound becomes an infinite sustaining chord/
//     texture (the "spectral freeze" of the Freeze/sustain pedals).
//   SMEAR — heavy time-averaging of magnitudes: percussive attacks
//     dissolve into ambient wash, the spectral blur effect.
//   ROBOTIZE — zero all phases (Laroche): the voice becomes a robot
//     monotone — periodicity collapses onto the frame rate.
//   WHISPERIZE — randomize phases while keeping magnitudes: voiced
//     speech loses its glottal periodicity, becomes whispered.
//
// Frame-synchronous processing: the module consumes hop-sized chunks
// internally; ProcessBlock handles arbitrary block sizes through the
// STFT's internal buffering.

#include <cstddef>
#include <vector>

#include "../dsp_algorithms/dsp_stft_processor.h"

#include <memory>

namespace XER::Audio::FX {

class FxSpectralFreeze {
public:
	enum class Mode {
		BYPASS,
		FREEZE,
		SMEAR,
		ROBOTIZE,
		WHISPERIZE,
	};

	FxSpectralFreeze();
	~FxSpectralFreeze();

	bool Initialize(float sample_rate, size_t fft_size = 2048);

	void SetMode(Mode mode);
	// Smear time constant in seconds (0.1..5).
	void SetSmearTime(float seconds);
	// Continuous morph 0..1 between dry and the spectral effect.
	void SetMix(float wet);
	// Re-capture the freeze spectrum while in FREEZE mode.
	void CaptureFreeze();

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();
	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	std::unique_ptr<DSP::STFTProcessor> stft_;
	Mode mode_ = Mode::BYPASS;
	float smear_seconds_ = 0.8f;
	float mix_ = 1.0f;

	std::vector<DSP::STFTProcessor::Complex> frozen_;
	std::vector<float> smear_mag_;
	float smear_coeff_ = 0.0f;
	unsigned rng_ = 123456789u;
	bool freeze_valid_ = false;
	bool smear_valid_ = false;

	// Block staging: the STFT works in hop chunks; accumulate input
	// here and drain the synthesis side.
	std::vector<float> in_stage_;
	size_t in_fill_ = 0;
	std::vector<float> out_stage_;
	size_t out_read_ = 0;
	size_t out_write_ = 0;
	size_t out_count_ = 0;
};

} // namespace XER::Audio::FX
