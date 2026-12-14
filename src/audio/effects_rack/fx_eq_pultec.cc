#include "fx_eq_pultec.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxEqPultec::FxEqPultec() = default;
FxEqPultec::~FxEqPultec() = default;

bool FxEqPultec::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	Reconfigure();
	return true;
}

void FxEqPultec::Reconfigure() {
	// Boost shelf shape: the passive boost network reads as a low-pass
	// corner slightly ABOVE the selected frequency with a mild
	// resonance — modelled with reduced Q low-pass at the corner.
	low_boost_shelf_lp_.Configure(DSP::BiquadType::LowPass, sample_rate_, low_freq_hz_ * 1.1f, 0.6f);
	// Attenuation network: corner slightly BELOW the selected frequency
	// and a steeper knee. This asymmetry is exactly why boost+atten
	// does not cancel: the boost curve reaches farther up while the
	// attenuation bites deeper at the bottom.
	low_atten_lp_.Configure(DSP::BiquadType::LowPass, sample_rate_, low_freq_hz_ * 0.9f, 0.9f);
	// High boost band extraction.
	const float q = std::clamp(2.5f - high_bandwidth_ * 2.0f, 0.5f, 2.5f);
	high_boost_bp_.Configure(DSP::BiquadType::BandPass, sample_rate_, high_boost_freq_hz_, q);
	// High atten shelf construction uses a low-pass at the atten corner.
	high_atten_lp_.Configure(DSP::BiquadType::LowPass, sample_rate_, high_atten_freq_hz_, 0.70710678f);
	configured_ = true;
}

void FxEqPultec::SetLowFreqHz(float hz) {
	low_freq_hz_ = std::clamp(hz, 20.0f, 120.0f);
	configured_ = false;
}
void FxEqPultec::SetLowBoost(float amount) {
	low_boost_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxEqPultec::SetLowAtten(float amount) {
	low_atten_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxEqPultec::SetHighBoostFreqHz(float hz) {
	high_boost_freq_hz_ = std::clamp(hz, 3000.0f, 16000.0f);
	configured_ = false;
}
void FxEqPultec::SetHighBoost(float amount) {
	high_boost_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxEqPultec::SetHighBandwidth(float bandwidth) {
	high_bandwidth_ = std::clamp(bandwidth, 0.0f, 1.0f);
	configured_ = false;
}
void FxEqPultec::SetHighAttenFreqHz(float hz) {
	high_atten_freq_hz_ = std::clamp(hz, 5000.0f, 20000.0f);
	configured_ = false;
}
void FxEqPultec::SetHighAtten(float amount) {
	high_atten_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxEqPultec::SetOutputColor(float amount) {
	output_color_ = std::clamp(amount, 0.0f, 1.0f);
}

bool FxEqPultec::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	if (!configured_) {
		Reconfigure();
	}
	// Gain scalings: full boost at the hardware's max is about +12 dB
	// at the low shelf — a 4x addition of the lowpassed copy. Atten max
	// is deeper relative: about -16 dB — 5x subtraction saturating.
	const float boost_gain = low_boost_ * 4.0f;
	const float atten_gain = low_atten_ * 5.0f;
	// Cross-coupling: each control loads the passive network of the
	// other. Boosting hard reduces the effective attenuation depth;
	// attenuating hard sharpens the resonant feel of the boost. 0.25
	// coupling constant is the commonly published modelling value.
	const float couple = 1.0f - 0.25f * std::min(low_boost_ + low_atten_, 1.0f);
	const float high_boost_gain = high_boost_ * 3.0f;
	const float high_atten_gain = high_atten_ * 4.0f;
	const float color_drive = 1.0f + output_color_ * 1.5f;

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];

		// Low end: boost adds the lowpassed copy back, atten subtracts
		// its own differently-shaped lowpassed copy. Because the two
		// corners and knees differ, simultaneous use carves the resonant
		// shelf rather than cancelling.
		const float lb = low_boost_shelf_lp_.ProcessSample(x);
		const float la = low_atten_lp_.ProcessSample(x);
		float y = x + lb * boost_gain * couple - la * atten_gain * couple;

		// High band: boost re-injects the extracted band.
		const float hb = high_boost_bp_.ProcessSample(x);
		y += hb * high_boost_gain;
		// High atten shelf: attenuate everything ABOVE the corner by
		// reducing the non-lowpassed portion — a shelf cut built from
		// the LP primitive.
		const float ha = high_atten_lp_.ProcessSample(x);
		const float high_part = x - ha;
		y -= high_part * (high_atten_gain * 0.25f);

		// Valve makeup stage: gentle even-order-weighted saturation.
		if (output_color_ > 0.0f) {
			const float driven = y * color_drive;
			float shaped = std::tanh(driven) + 0.05f * output_color_ * driven * driven;
			shaped /= std::tanh(color_drive) + 0.05f * output_color_ * color_drive * color_drive;
			y = y * (1.0f - output_color_ * 0.5f) + shaped * output_color_ * 1.5f;
		}

		output[i] = y;
	}
	return true;
}

void FxEqPultec::Reset() {
	low_boost_shelf_lp_.Reset();
	low_atten_lp_.Reset();
	high_boost_bp_.Reset();
	high_atten_lp_.Reset();
}

std::string FxEqPultec::GetReport() const {
	return "Pultec: low=" + std::to_string(low_freq_hz_) + "Hz +" +
	       std::to_string(low_boost_) + "/-" + std::to_string(low_atten_);
}

}  // namespace XER::Audio::FX
