#include "fx_enhancer_crossfeed.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxEnhancerCrossfeed::FxEnhancerCrossfeed() = default;
FxEnhancerCrossfeed::~FxEnhancerCrossfeed() = default;

bool FxEnhancerCrossfeed::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	// Head-shadow turnover: the contralateral path loses high frequency
	// energy above ~700 Hz in the bs2b tuning.
	lowpass_l_.Configure(DSP::BiquadType::LowPass, sample_rate, 700.0f, 0.5f);
	lowpass_r_.Configure(DSP::BiquadType::LowPass, sample_rate, 700.0f, 0.5f);
	// 1 ms is far beyond any interaural delay.
	delay_l_.Initialize(static_cast<size_t>(0.001f * sample_rate) + 4);
	delay_r_.Initialize(static_cast<size_t>(0.001f * sample_rate) + 4);
	return true;
}

void FxEnhancerCrossfeed::SetAmount(float amount) {
	amount_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxEnhancerCrossfeed::SetDelayUs(float microseconds) {
	delay_us_ = std::clamp(microseconds, 100.0f, 600.0f);
}

bool FxEnhancerCrossfeed::ProcessBlock(const float* input_left,
                                       const float* input_right,
                                       size_t frame_count,
                                       float* output_left, float* output_right) {
	if (input_left == nullptr || input_right == nullptr ||
	    output_left == nullptr || output_right == nullptr) {
		return false;
	}
	const DSP::DenormalGuard denormal_guard_;

	const float itd = delay_us_ * 1.0e-6f * sample_rate_;
	// bs2b-derived crossfeed levels: lows cross at about -4.5 dB of the
	// ipsilateral signal, highs at about -9.5 dB; both scaled by the
	// user amount. Direct level drops slightly so loudness is roughly
	// unity-gain through the effect.
	const float cross_low = amount_ * 0.60f;
	const float cross_high = amount_ * 0.33f;
	const float direct = 1.0f - amount_ * 0.15f;

	for (size_t i = 0; i < frame_count; ++i) {
		const float l = input_left[i];
		const float r = input_right[i];

		// Split each side into the low (head-transparent) and high
		// (head-shadowed) contralateral contributions.
		const float l_low = lowpass_l_.ProcessSample(l);
		const float r_low = lowpass_r_.ProcessSample(r);
		const float l_high = l - l_low;
		const float r_high = r - r_low;

		// Interaural delay applies to the whole contralateral path.
		delay_l_.Write(l_low * cross_low + l_high * cross_high);
		delay_r_.Write(r_low * cross_low + r_high * cross_high);
		const float from_l = delay_l_.ReadFractional(itd);
		const float from_r = delay_r_.ReadFractional(itd);

		output_left[i] = l * direct + from_r;
		output_right[i] = r * direct + from_l;
	}
	return true;
}

void FxEnhancerCrossfeed::Reset() {
	lowpass_l_.Reset();
	lowpass_r_.Reset();
}

std::string FxEnhancerCrossfeed::GetReport() const {
	return "Crossfeed: amount=" + std::to_string(amount_) +
		" itd=" + std::to_string(delay_us_) + "us";
}

} // namespace XER::Audio::FX
