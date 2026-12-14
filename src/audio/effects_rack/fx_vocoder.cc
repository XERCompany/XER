#include "fx_vocoder.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxVocoder::FxVocoder() = default;
FxVocoder::~FxVocoder() = default;

bool FxVocoder::Initialize(float sample_rate, int band_count) {
	if (sample_rate <= 0.0f || band_count < 4) {
		return false;
	}
	sample_rate_ = sample_rate;
	bands_.resize(static_cast<size_t>(std::clamp(band_count, 4, 32)));
	ConfigureBands();
	return true;
}

void FxVocoder::SetBandCount(int count) {
	bands_.resize(static_cast<size_t>(std::clamp(count, 4, 32)));
	ConfigureBands();
}

void FxVocoder::SetRangeHz(float low_hz, float high_hz) {
	low_hz_ = std::clamp(low_hz, 40.0f, 500.0f);
	high_hz_ = std::clamp(high_hz, low_hz_ * 4.0f, sample_rate_ * 0.4f);
	ConfigureBands();
}

void FxVocoder::SetEnvelopeSpeedMs(float attack_ms, float release_ms) {
	attack_ms_ = std::clamp(attack_ms, 0.5f, 50.0f);
	release_ms_ = std::clamp(release_ms, 5.0f, 300.0f);
}

void FxVocoder::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

// Logarithmic spacing — the mel-ish layout of the analog originals:
// speech intelligibility lives in the density of low-mid bands, not in
// linear coverage. Band-pass Q proportional to center frequency keeps
// the fractional bandwidth constant across the bank.
void FxVocoder::ConfigureBands() {
	const size_t count = bands_.size();
	if (count == 0) {
		return;
	}
	const float ratio = std::pow(high_hz_ / low_hz_, 1.0f / static_cast<float>(count - 1));
	for (size_t i = 0; i < count; ++i) {
		Band& band = bands_[i];
		band.center_hz = low_hz_ * std::pow(ratio, static_cast<float>(i));
		// Q ~ constant fractional bandwidth of about a third octave.
		const float q = band.center_hz / (band.center_hz * 0.35f + 20.0f) * 1.2f;
		band.analysis.Configure(DSP::BiquadType::BandPass, sample_rate_, band.center_hz, q);
		band.synthesis.Configure(DSP::BiquadType::BandPass, sample_rate_, band.center_hz, q);
		band.envelope = 0.0f;
	}
}

bool FxVocoder::ProcessBlock(const float* modulator, const float* carrier,
	size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (modulator == nullptr || carrier == nullptr || output == nullptr || bands_.empty()) {
		return false;
	}
	const float attack_coeff = std::exp(-1.0f / (attack_ms_ * 0.001f * sample_rate_));
	const float release_coeff = std::exp(-1.0f / (release_ms_ * 0.001f * sample_rate_));
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float mod = modulator[i];
		const float car = carrier[i];
		float voiced = 0.0f;

		for (auto& band : bands_) {
			const float analyzed = band.analysis.ProcessSample(mod);
			const float abs_a = std::abs(analyzed);
			const float coeff = abs_a > band.envelope ? attack_coeff : release_coeff;
			band.envelope = coeff * band.envelope + (1.0f - coeff) * abs_a;

			const float synth = band.synthesis.ProcessSample(car);
			voiced += synth * band.envelope;
		}

		// Normalize: band envelopes are sub-unit amplitudes and the bank
		// overlaps — scale up so the output sits near carrier loudness.
		output[i] = car * dry + voiced * mix_ * 6.0f;
	}
	return true;
}

void FxVocoder::Reset() {
	for (auto& band : bands_) {
		band.analysis.Reset();
		band.synthesis.Reset();
		band.envelope = 0.0f;
	}
}

std::string FxVocoder::GetReport() const {
	return "Vocoder: bands=" + std::to_string(bands_.size()) +
		" range=" + std::to_string(low_hz_) + "-" + std::to_string(high_hz_) + "Hz";
}

}  // namespace XER::Audio::FX
