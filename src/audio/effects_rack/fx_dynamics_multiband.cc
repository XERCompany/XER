#include "fx_dynamics_multiband.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;

float LinToDb(float x) {
	return 20.0f * std::log10(std::max(x, 1e-9f));
}

float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}

}  // namespace

FxDynamicsMultiband::FxDynamicsMultiband() = default;
FxDynamicsMultiband::~FxDynamicsMultiband() = default;

bool FxDynamicsMultiband::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	ConfigureCrossovers(250.0f, 4000.0f);
	return true;
}

void FxDynamicsMultiband::SetCrossoverHz(float low_mid_hz, float mid_high_hz) {
	ConfigureCrossovers(low_mid_hz, mid_high_hz);
}

void FxDynamicsMultiband::SetBandParams(int band, float threshold_db, float ratio,
	float attack_ms, float release_ms) {
	if (band < 0 || band >= kBands) {
		return;
	}
	BandComp& b = bands_[static_cast<size_t>(band)];
	b.threshold_db = threshold_db;
	b.ratio = std::max(1.0f, ratio);
	b.attack_ms = std::max(0.1f, attack_ms);
	b.release_ms = std::max(1.0f, release_ms);
}

void FxDynamicsMultiband::SetBandGainDb(int band, float gain_db) {
	if (band < 0 || band >= kBands) {
		return;
	}
	bands_[static_cast<size_t>(band)].gain_db = gain_db;
}

void FxDynamicsMultiband::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

// The two split paths use the SAME biquad structure but independent
// coefficient sets: low-pass Butterworth for the low branch, high-pass
// for the high branch, both at the crossover frequency.
void FxDynamicsMultiband::ConfigureCrossovers(float low_mid_hz, float mid_high_hz) {
	lm_hz_ = std::clamp(low_mid_hz, 40.0f, sample_rate_ * 0.2f);
	mh_hz_ = std::clamp(mid_high_hz, lm_hz_ * 1.5f, sample_rate_ * 0.45f);

	// Q = 1/sqrt(2) makes each biquad the Butterworth section of the LR2
	// pair; cascading two identical ones per branch yields the squared
	// Butterworth response whose low+high sum is flat at the crossover.
	constexpr float kButterQ = 0.70710678118654752f;
	for (int stage = 0; stage < 2; ++stage) {
		lm_lp_[stage].Configure(DSP::BiquadType::LowPass, sample_rate_, lm_hz_, kButterQ);
		lm_hp_[stage].Configure(DSP::BiquadType::HighPass, sample_rate_, lm_hz_, kButterQ);
		mh_lp_[stage].Configure(DSP::BiquadType::LowPass, sample_rate_, mh_hz_, kButterQ);
		mh_hp_[stage].Configure(DSP::BiquadType::HighPass, sample_rate_, mh_hz_, kButterQ);
	}
}

bool FxDynamicsMultiband::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];

		// Two-stage split: first separate LOW from the rest at low-mid,
		// then split the rest into MID and HIGH at mid-high. LR2 cascade:
		// each branch passes its Butterworth section twice.
		const float low = lm_lp_[1].ProcessSample(lm_lp_[0].ProcessSample(sample));
		const float rest = lm_hp_[1].ProcessSample(lm_hp_[0].ProcessSample(sample));
		const float mid = mh_lp_[1].ProcessSample(mh_lp_[0].ProcessSample(rest));
		const float high = mh_hp_[1].ProcessSample(mh_hp_[0].ProcessSample(rest));

		// Per-band compression, same ballistics as the single-band unit.
		float band_inputs[kBands] = {low, mid, high};
		float band_outputs[kBands] = {0.0f, 0.0f, 0.0f};
		for (int band = 0; band < kBands; ++band) {
			BandComp& bc = bands_[static_cast<size_t>(band)];
			const float abs_v = std::abs(band_inputs[band]);
			const float env_release = std::exp(-1.0f / (bc.release_ms * 0.0005f * sample_rate_));
			bc.envelope = abs_v > bc.envelope ? abs_v : bc.envelope * env_release;

			const float env_db = LinToDb(bc.envelope);
			float target = 0.0f;
			if (env_db > bc.threshold_db) {
				const float over = env_db - bc.threshold_db;
				target = -(over - over / bc.ratio);
			}
			const float ga = std::exp(-1.0f / (bc.attack_ms * 0.001f * sample_rate_));
			const float gr = std::exp(-1.0f / (bc.release_ms * 0.001f * sample_rate_));
			const float coeff = target < bc.gain_smooth_db ? ga : gr;
			bc.gain_smooth_db += (target - bc.gain_smooth_db) * (1.0f - coeff);

			band_outputs[band] = band_inputs[band] * DbToLin(bc.gain_smooth_db + bc.gain_db);
		}

		// LR2 bands recombine with inverted polarity on one branch — the
		// textbook phase correction. Subtracting HIGH-side content would
		// flip the sign; summing with the sign baked into the high branch
		// keeps the flat-sum property.
		const float processed = band_outputs[0] + band_outputs[1] - band_outputs[2];
		output[i] = sample * dry + processed * mix_;
	}
	return true;
}

void FxDynamicsMultiband::Reset() {
	for (auto& bc : bands_) {
		bc.envelope = 0.0f;
		bc.gain_smooth_db = 0.0f;
	}
	for (int stage = 0; stage < 2; ++stage) {
		lm_lp_[stage].Reset();
		lm_hp_[stage].Reset();
		mh_lp_[stage].Reset();
		mh_hp_[stage].Reset();
	}
}

std::string FxDynamicsMultiband::GetReport() const {
	return "Multiband3: th=[" + std::to_string(bands_[0].threshold_db) + "," +
		std::to_string(bands_[1].threshold_db) + "," +
		std::to_string(bands_[2].threshold_db) + "]";
}

}  // namespace XER::Audio::FX
