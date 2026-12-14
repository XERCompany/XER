#include "fx_distortion_tube.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

DistortionTube::DistortionTube()
	: drive_(2.0f),
	  output_gain_(0.8f) {
	perf_counter_.Enable();
}

DistortionTube::~DistortionTube() = default;

void DistortionTube::SetDrive(float drive) {
	drive_ = std::max(0.1f, drive);
}

void DistortionTube::SetOutputGain(float gain) {
	output_gain_ = std::max(0.0f, gain);
}

void DistortionTube::Initialize(float sample_rate) {
	oversampler_ready_ = oversampler_.Initialize(4, sample_rate);
}
void DistortionTube::SetOversampling(bool enabled) {
	oversampling_enabled_ = enabled;
}
float DistortionTube::GetLatencySamples() const {
	return (oversampling_enabled_ && oversampler_ready_)
		? oversampler_.GetLatencySamples()
		: 0.0f;
}

bool DistortionTube::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}

	perf_counter_.StartCounter("fx_tube");
	const bool os = oversampling_enabled_ && oversampler_ready_;
	const float drive = drive_;
	for (size_t i = 0; i < frame_count; ++i) {
		float y;
		if (os) {
			// 4x oversampled saturation: the harmonics tanh generates
			// extend many octaves above the input band; at base rate
			// everything above Nyquist mirrors back as inharmonic
			// aliasing. The oversampler's anti-imaging FIR removes the
			// ultrasonic content before decimation, so what remains in
			// band is the analog-like harmonic series only.
			const float x = input[i];
			y = oversampler_.Process(x, [drive](float v) {
				return std::tanh(v * drive);
			});
		} else {
			y = std::tanh(input[i] * drive);
		}
		output[i] = y * output_gain_;
	}
	perf_counter_.StopCounter("fx_tube");
	return true;
}

std::string DistortionTube::GetReport() const {
	return "Tube: drive=" + std::to_string(drive_) +
		", gain=" + std::to_string(output_gain_);
}

}  // namespace XER::Audio::FX
