#include "dsp_oversampler.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::DSP {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

Oversampler::Oversampler() = default;
Oversampler::~Oversampler() = default;

bool Oversampler::Initialize(int factor, float sample_rate) {
	if ((factor != 2 && factor != 4) || sample_rate <= 0.0f) return false;
	factor_ = factor;
	sample_rate_ = sample_rate;

	// Windowed-sinc lowpass, cutoff slightly inside the base-rate
	// Nyquist referred to the oversampled rate (0.5/factor normalized),
	// Blackman window — ~74 dB stopband, enough that aliased images
	// sit below the noise floor of subsequent 16-bit or analog-chain
	// output. 32 taps at 2x, 48 at 4x: longer filters cost CPU in the
	// inner loop for diminishing audible return.
	const int taps = factor == 2 ? 33 : 49;
	fir_.assign(taps, 0.0f);
	fir_half_len_ = (taps - 1) / 2;
	const float fc = 0.45f / static_cast<float>(factor);  // normalized to os rate
	float sum = 0.0f;
	for (int i = 0; i < taps; ++i) {
		const float n = static_cast<float>(i - fir_half_len_);
		float sinc = 1.0f;
		if (n != 0.0f) {
			sinc = std::sin(2.0f * kPi * fc * n) / (kPi * n) * 2.0f * fc;
		} else {
			sinc = 2.0f * fc;
		}
		// Blackman window.
		const float w = 0.42f - 0.5f * std::cos(2.0f * kPi * i / (taps - 1)) +
			0.08f * std::cos(4.0f * kPi * i / (taps - 1));
		fir_[i] = sinc * w;
		sum += fir_[i];
	}
	// Unity DC gain at the oversampled rate; the interpolation
	// amplitude correction (x factor) is applied at zero-stuffing.
	for (float& c : fir_) c /= sum;

	history_.assign(taps, 0.0f);
	nl_history_.assign(taps, 0.0f);
	hist_pos_ = 0;
	nl_pos_ = 0;
	phase_ = 0;
	// Latency in base-rate samples: the symmetric FIR group delay at
	// the os rate, converted back.
	latency_base_samples_ =
		static_cast<float>(fir_half_len_) / static_cast<float>(factor);
	return true;
}

void Oversampler::Reset() {
	std::fill(history_.begin(), history_.end(), 0.0f);
	std::fill(nl_history_.begin(), nl_history_.end(), 0.0f);
	hist_pos_ = 0;
	nl_pos_ = 0;
	phase_ = 0;
}

} // namespace XER::Audio::DSP
