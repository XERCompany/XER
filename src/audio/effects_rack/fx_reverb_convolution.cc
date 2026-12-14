#include "fx_reverb_convolution.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>

namespace XER::Audio::FX {

ReverbConvolution::ReverbConvolution()
	: mix_(0.3f) {}

ReverbConvolution::~ReverbConvolution() = default;

bool ReverbConvolution::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// 256-sample partitions: 5.3 ms latency at 48 kHz, realtime cost for
	// hall-length IRs. Small enough that guitar-cabinet IRs (usually
	// under 100 ms) still partition cleanly.
	return convolution_.Initialize(256, sample_rate);
}

bool ReverbConvolution::LoadImpulseResponse(const float* ir, size_t ir_size) {
	return convolution_.SetImpulseResponse(ir, ir_size);
}

void ReverbConvolution::SetMix(float mix) {
	mix_ = std::clamp(mix, 0.0f, 1.0f);
}

bool ReverbConvolution::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr || frame_count == 0) {
		return false;
	}

	// Scratch is sized once per stream block size — grows only, never
	// allocates in steady state.
	if (wet_scratch_.size() < frame_count) {
		wet_scratch_.resize(frame_count, 0.0f);
	}
	if (!convolution_.ProcessBlock(input, frame_count, wet_scratch_.data())) {
		return false;
	}

	for (size_t i = 0; i < frame_count; ++i) {
		output[i] = input[i] * (1.0f - mix_) + wet_scratch_[i] * mix_;
	}
	return true;
}

std::string ReverbConvolution::GetReport() const {
	return "ReverbConv: mix=" + std::to_string(mix_) +
		", " + convolution_.GetReport();
}

}  // namespace XER::Audio::FX
