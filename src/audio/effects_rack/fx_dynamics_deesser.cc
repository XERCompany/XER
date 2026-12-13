#include "fx_dynamics_deesser.h"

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

FxDynamicsDeesser::FxDynamicsDeesser() = default;
FxDynamicsDeesser::~FxDynamicsDeesser() = default;

bool FxDynamicsDeesser::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	UpdateBandpass();
	return true;
}

void FxDynamicsDeesser::SetCenterHz(float hz) {
	center_hz_ = std::clamp(hz, 2000.0f, std::min(12000.0f, sample_rate_ * 0.4f));
	UpdateBandpass();
}

void FxDynamicsDeesser::SetThresholdDb(float db) {
	threshold_db_ = db;
}

void FxDynamicsDeesser::SetRatio(float ratio) {
	ratio_ = std::clamp(ratio, 1.0f, 20.0f);
}

void FxDynamicsDeesser::SetRangeDb(float max_reduction_db) {
	range_db_ = std::clamp(max_reduction_db, 0.0f, 48.0f);
}

void FxDynamicsDeesser::SetMode(Mode mode) {
	mode_ = mode;
}

void FxDynamicsDeesser::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

// RBJ band-pass with constant skirt gain — a reasonable sibilant probe:
// narrow enough to ignore vowels, wide enough not to ring.
void FxDynamicsDeesser::UpdateBandpass() {
	const float w0 = 2.0f * kPi * center_hz_ / sample_rate_;
	const float alpha = std::sin(w0) / (2.0f * 1.2f);  // Q = 1.2
	const float cosw0 = std::cos(w0);
	const float a0 = 1.0f + alpha;
	bp_b0_ = alpha / a0;
	bp_b2_ = -alpha / a0;
	bp_a1_ = -2.0f * cosw0 / a0;
	bp_a2_ = (1.0f - alpha) / a0;
}

bool FxDynamicsDeesser::ProcessBlock(const float* input, size_t frame_count, float* output) {
	if (input == nullptr || output == nullptr) {
		return false;
	}

	// Detection envelopes: fast enough to catch the 's' onset (~2 ms),
	// release slower so gain does not chatter inside one sibilant.
	const float env_attack = std::exp(-1.0f / (0.002f * sample_rate_));
	const float env_release = std::exp(-1.0f / (0.040f * sample_rate_));
	const float gain_attack = std::exp(-1.0f / (0.005f * sample_rate_));
	const float gain_release = std::exp(-1.0f / (0.080f * sample_rate_));

	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];

		// Sibilant band extraction.
		const float band = bp_b0_ * sample + bp_b2_ * bp_x2_ -
			bp_a1_ * bp_y1_ - bp_a2_ * bp_y2_;
		bp_x2_ = bp_x1_;
		bp_x1_ = sample;
		bp_y2_ = bp_y1_;
		bp_y1_ = band;

		const float abs_band = std::abs(band);
		const float abs_full = std::abs(sample);
		env_band_ = abs_band > env_band_ ? abs_band : env_band_ * env_release;
		env_full_ = abs_full > env_full_ ? abs_full : env_full_ * env_release;
		(void)env_attack;

		// Relative detection: how much louder is the band than what the
		// broadband level would predict — sibilance is a ratio event.
		const float rel_db = LinToDb(env_band_) - LinToDb(env_full_);
		float target_gain_db = 0.0f;
		if (rel_db > threshold_db_) {
			const float over = rel_db - threshold_db_;
			target_gain_db = -std::min(range_db_, over - over / ratio_);
		}

		const float coeff = target_gain_db < gain_db_ ? gain_attack : gain_release;
		gain_db_ += (target_gain_db - gain_db_) * (1.0f - coeff);
		const float gain = DbToLin(gain_db_);

		if (mode_ == Mode::SPLIT_BAND) {
			// Reduce only the band content: subtract the attenuated copy
			// of the band-passed signal. Non-sibilant content passes
			// untouched, which is what makes split mode transparent.
			output[i] = sample - band * (1.0f - gain) * mix_;
		} else {
			output[i] = sample * (mix_ * gain + (1.0f - mix_));
		}
	}
	return true;
}

void FxDynamicsDeesser::Reset() {
	bp_x1_ = bp_x2_ = bp_y1_ = bp_y2_ = 0.0f;
	env_band_ = env_full_ = 0.0f;
	gain_db_ = 0.0f;
}

std::string FxDynamicsDeesser::GetReport() const {
	return "Deesser: center=" + std::to_string(center_hz_) + "Hz th=" +
		std::to_string(threshold_db_) + " ratio=" + std::to_string(ratio_) +
		(mode_ == Mode::SPLIT_BAND ? " split" : " broadband");
}

}  // namespace XER::Audio::FX
