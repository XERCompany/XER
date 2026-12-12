#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"
#include "audio/dsp_algorithms/dsp_pitch_shifter_granular.h"

namespace XER::Audio::FX {

enum class VoiceTransformPreset {
	Clean,
	Chipmunk,
	Helium,
	Deep,
	Demon,
	Robot,
	Alien,
	Radio,
	Megaphone,
	Whisper,
};

// TikTok/DAW-style realtime voice transformer built from XER DSP primitives:
// granular pitch shifting, approximate formant resonator, band limiting,
// ring modulation, noise injection and controlled nonlinear saturation.
class FxVoiceTransformer {
public:
	FxVoiceTransformer();

	bool Initialize(float sample_rate, size_t max_block_frames);
	void SetPreset(VoiceTransformPreset preset);
	void SetPitchRatio(float ratio);
	void SetFormantShiftSemitones(float semitones);
	void SetRobotMix(float mix);
	void SetNoiseMix(float mix);
	void SetDrive(float drive);
	bool ProcessBlock(const float* input, size_t frames, float* output);
	void Reset();
	std::string GetReport() const;

	static std::string PresetName(VoiceTransformPreset preset);

private:
	float sample_rate_ = 48000.0f;
	size_t max_block_frames_ = 0;
	VoiceTransformPreset preset_ = VoiceTransformPreset::Clean;
	float pitch_ratio_ = 1.0f;
	float formant_shift_semitones_ = 0.0f;
	float robot_mix_ = 0.0f;
	float noise_mix_ = 0.0f;
	float drive_ = 0.0f;
	float band_center_hz_ = 1200.0f;
	float lowpass_hz_ = 18000.0f;
	float highpass_hz_ = 40.0f;
	float ring_hz_ = 45.0f;
	float ring_phase_ = 0.0f;
	unsigned int noise_state_ = 0x1234567u;

	XER::Audio::DSP::GranularPitchShifter pitch_shifter_;
	XER::Audio::DSP::BiquadProcessor formant_resonator_;
	XER::Audio::DSP::BiquadProcessor lowpass_;
	XER::Audio::DSP::BiquadProcessor highpass_;
	std::vector<float> pitch_buffer_;
};

}  // namespace XER::Audio::FX
