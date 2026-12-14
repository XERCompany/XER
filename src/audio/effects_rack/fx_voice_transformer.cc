#include "fx_voice_transformer.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace XER::Audio::FX {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float SemitoneRatio(float semitones) {
	return std::pow(2.0f, semitones / 12.0f);
}

}  // namespace

FxVoiceTransformer::FxVoiceTransformer() = default;

bool FxVoiceTransformer::Initialize(float sample_rate, size_t max_block_frames) {
	if (sample_rate <= 1000.0f || max_block_frames == 0) return false;
	sample_rate_ = sample_rate;
	max_block_frames_ = max_block_frames;
	const size_t grain = std::max<size_t>(256u, static_cast<size_t>(sample_rate_ * 0.035f));
	const size_t max_delay = static_cast<size_t>(sample_rate_ * 0.30f);
	if (!pitch_shifter_.Initialize(sample_rate_, grain, max_delay)) return false;
	pitch_buffer_.assign(max_block_frames_, 0.0f);
	SetPreset(preset_);
	return true;
}

void FxVoiceTransformer::SetPreset(VoiceTransformPreset preset) {
	preset_ = preset;
	pitch_ratio_ = 1.0f;
	formant_shift_semitones_ = 0.0f;
	robot_mix_ = 0.0f;
	noise_mix_ = 0.0f;
	drive_ = 0.0f;
	band_center_hz_ = 1200.0f;
	lowpass_hz_ = 18000.0f;
	highpass_hz_ = 40.0f;
	ring_hz_ = 45.0f;

	switch (preset) {
		case VoiceTransformPreset::Clean:
			break;
		case VoiceTransformPreset::Chipmunk:
			pitch_ratio_ = 1.72f; formant_shift_semitones_ = 6.0f; highpass_hz_ = 160.0f; break;
		case VoiceTransformPreset::Helium:
			pitch_ratio_ = 1.58f; formant_shift_semitones_ = 8.0f; highpass_hz_ = 220.0f; break;
		case VoiceTransformPreset::Deep:
			pitch_ratio_ = 0.68f; formant_shift_semitones_ = -5.0f; lowpass_hz_ = 9000.0f; break;
		case VoiceTransformPreset::Demon:
			pitch_ratio_ = 0.56f; formant_shift_semitones_ = -7.0f; drive_ = 0.38f; robot_mix_ = 0.12f; ring_hz_ = 31.0f; break;
		case VoiceTransformPreset::Robot:
			robot_mix_ = 0.88f; ring_hz_ = 52.0f; band_center_hz_ = 950.0f; drive_ = 0.12f; break;
		case VoiceTransformPreset::Alien:
			pitch_ratio_ = 1.18f; formant_shift_semitones_ = 3.0f; robot_mix_ = 0.42f; ring_hz_ = 34.0f; break;
		case VoiceTransformPreset::Radio:
			band_center_hz_ = 1450.0f; highpass_hz_ = 380.0f; lowpass_hz_ = 3100.0f; drive_ = 0.18f; break;
		case VoiceTransformPreset::Megaphone:
			band_center_hz_ = 1050.0f; highpass_hz_ = 300.0f; lowpass_hz_ = 3900.0f; drive_ = 0.48f; noise_mix_ = 0.025f; break;
		case VoiceTransformPreset::Whisper:
			noise_mix_ = 0.34f; highpass_hz_ = 500.0f; lowpass_hz_ = 8200.0f; formant_shift_semitones_ = 2.0f; break;
	}
	pitch_shifter_.SetPitchRatio(pitch_ratio_);
}

void FxVoiceTransformer::SetPitchRatio(float ratio) {
	pitch_ratio_ = std::clamp(ratio, 0.35f, 2.8f);
	pitch_shifter_.SetPitchRatio(pitch_ratio_);
}

void FxVoiceTransformer::SetFormantShiftSemitones(float semitones) {
	formant_shift_semitones_ = std::clamp(semitones, -12.0f, 12.0f);
}

void FxVoiceTransformer::SetRobotMix(float mix) {
	robot_mix_ = std::clamp(mix, 0.0f, 1.0f);
}

void FxVoiceTransformer::SetNoiseMix(float mix) {
	noise_mix_ = std::clamp(mix, 0.0f, 1.0f);
}

void FxVoiceTransformer::SetDrive(float drive) {
	drive_ = std::clamp(drive, 0.0f, 1.0f);
}

bool FxVoiceTransformer::ProcessBlock(const float* input, size_t frames, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr || frames == 0 || frames > max_block_frames_) return false;
	if (!pitch_shifter_.ProcessBlock(input, frames, pitch_buffer_.data())) return false;

	const float formant_center = std::clamp(band_center_hz_ * SemitoneRatio(formant_shift_semitones_), 180.0f, sample_rate_ * 0.42f);
	formant_resonator_.Configure(XER::Audio::DSP::BiquadType::BandPass, sample_rate_, formant_center, 1.1f);
	lowpass_.Configure(XER::Audio::DSP::BiquadType::LowPass, sample_rate_, std::min(lowpass_hz_, sample_rate_ * 0.45f), 0.707f);
	highpass_.Configure(XER::Audio::DSP::BiquadType::HighPass, sample_rate_, std::max(20.0f, highpass_hz_), 0.707f);
	const float formant_mix = std::clamp(std::abs(formant_shift_semitones_) / 12.0f * 0.62f, 0.0f, 0.62f);
	const float ring_increment = 2.0f * kPi * ring_hz_ / sample_rate_;

	for (size_t frame = 0; frame < frames; ++frame) {
		float sample = pitch_buffer_[frame];
		const float resonant = formant_resonator_.ProcessSample(sample);
		sample = sample * (1.0f - formant_mix) + resonant * formant_mix * 1.8f;

		ring_phase_ += ring_increment;
		if (ring_phase_ > 2.0f * kPi) ring_phase_ -= 2.0f * kPi;
		const float ring = sample * std::sin(ring_phase_);
		sample = sample * (1.0f - robot_mix_) + ring * robot_mix_;

		noise_state_ = noise_state_ * 1664525u + 1013904223u;
		const float noise = static_cast<float>((noise_state_ >> 9) & 0xffffu) / 32768.0f - 1.0f;
		sample += noise * noise_mix_ * std::min(1.0f, std::abs(sample) * 5.0f + 0.08f);

		sample = highpass_.ProcessSample(sample);
		sample = lowpass_.ProcessSample(sample);
		if (drive_ > 0.0f) {
			sample = std::tanh(sample * (1.0f + drive_ * 7.0f)) / (1.0f + drive_ * 0.65f);
		}
		output[frame] = sample;
	}
	return true;
}

void FxVoiceTransformer::Reset() {
	pitch_shifter_.Reset();
	formant_resonator_.Reset();
	lowpass_.Reset();
	highpass_.Reset();
	ring_phase_ = 0.0f;
}

std::string FxVoiceTransformer::GetReport() const {
	std::ostringstream out;
	out << "VoiceTransformer: preset=" << PresetName(preset_)
	    << " pitch=" << pitch_ratio_
	    << " formant=" << formant_shift_semitones_
	    << " robot=" << robot_mix_
	    << " noise=" << noise_mix_
	    << " drive=" << drive_
	    << " band=" << highpass_hz_ << "-" << lowpass_hz_;
	return out.str();
}

std::string FxVoiceTransformer::PresetName(VoiceTransformPreset preset) {
	switch (preset) {
		case VoiceTransformPreset::Clean: return "clean";
		case VoiceTransformPreset::Chipmunk: return "chipmunk";
		case VoiceTransformPreset::Helium: return "helium";
		case VoiceTransformPreset::Deep: return "deep";
		case VoiceTransformPreset::Demon: return "demon";
		case VoiceTransformPreset::Robot: return "robot";
		case VoiceTransformPreset::Alien: return "alien";
		case VoiceTransformPreset::Radio: return "radio";
		case VoiceTransformPreset::Megaphone: return "megaphone";
		case VoiceTransformPreset::Whisper: return "whisper";
	}
	return "unknown";
}

}  // namespace XER::Audio::FX
