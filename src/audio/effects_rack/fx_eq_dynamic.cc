#include "fx_eq_dynamic.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float CoeffForMs(float ms, float sample_rate) {
	return std::exp(-1.0f / (ms * 0.001f * sample_rate));
}
float LinToDb(float lin) {
	return 20.0f * std::log10(std::max(lin, 1.0e-9f));
}
}

FxEqDynamic::FxEqDynamic() = default;
FxEqDynamic::~FxEqDynamic() = default;

bool FxEqDynamic::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	analysis_bp_.Configure(DSP::BiquadType::BandPass, sample_rate, freq_hz_, q_);
	injection_bp_.Configure(DSP::BiquadType::BandPass, sample_rate, freq_hz_, q_);
	configured_freq_ = freq_hz_;
	configured_q_ = q_;
	return true;
}

void FxEqDynamic::SetFrequencyHz(float hz) {
	freq_hz_ = std::clamp(hz, 20.0f, 20000.0f);
}
void FxEqDynamic::SetQ(float q) {
	q_ = std::clamp(q, 0.3f, 8.0f);
}
void FxEqDynamic::SetThresholdDb(float db) {
	threshold_db_ = std::clamp(db, -80.0f, 0.0f);
}
void FxEqDynamic::SetRangeDb(float db) {
	range_db_ = std::clamp(db, 0.0f, 24.0f);
}
void FxEqDynamic::SetAttackMs(float ms) {
	attack_ms_ = std::clamp(ms, 0.1f, 100.0f);
}
void FxEqDynamic::SetReleaseMs(float ms) {
	release_ms_ = std::clamp(ms, 5.0f, 1000.0f);
}
void FxEqDynamic::SetMode(Mode mode) {
	mode_ = mode;
}

bool FxEqDynamic::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// Lazy reconfigure so live parameter moves track.
	if (configured_freq_ != freq_hz_ || configured_q_ != q_) {
		analysis_bp_.Configure(DSP::BiquadType::BandPass, sample_rate_, freq_hz_, q_);
		injection_bp_.Configure(DSP::BiquadType::BandPass, sample_rate_, freq_hz_, q_);
		configured_freq_ = freq_hz_;
		configured_q_ = q_;
	}
	const float atk = CoeffForMs(attack_ms_, sample_rate_);
	const float rel = CoeffForMs(release_ms_, sample_rate_);
	const float atk_g = CoeffForMs(5.0f, sample_rate_);
	// Threshold in linear band magnitude.
	const float thr_lin = std::pow(10.0f, threshold_db_ / 20.0f);

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];
		// Band envelope: magnitude of the analysis band content.
		const float band_probe = analysis_bp_.ProcessSample(x);
		const float mag = std::fabs(band_probe);
		const float coeff = (mag > env_) ? atk : rel;
		env_ = mag + (env_ - mag) * coeff;

		// Dynamic gain: how far above threshold the band sits, mapped to
		// 0..range_db of swing, direction by mode. Soft engagement curve
		// rather than a hard step — a hard step is audible as flutter on
		// material hovering near the threshold.
		float gain_db = 0.0f;
		if (env_ > thr_lin) {
			const float over_db = LinToDb(env_ / thr_lin);
			const float t = std::clamp(over_db / 12.0f, 0.0f, 1.0f);  // 12 dB engagement window
			const float shaped = t * t * (3.0f - 2.0f * t);            // smoothstep
			gain_db = shaped * range_db_;
		}
		const float sign = (mode_ == Mode::CUT) ? -1.0f : 1.0f;
		const float target = std::pow(10.0f, sign * gain_db / 20.0f);
		gain_smooth_ = target + (gain_smooth_ - target) * atk_g;

		// Injection: extract the band with a second stateful filter and
		// re-add it scaled. Band content at scale 1 reconstructs the dry
		// path — (gain - 1) is the correction term added on top.
		const float band = injection_bp_.ProcessSample(x);
		output[i] = x + band * (gain_smooth_ - 1.0f);
	}
	return true;
}

void FxEqDynamic::Reset() {
	analysis_bp_.Reset();
	injection_bp_.Reset();
	env_ = 0.0f;
	gain_smooth_ = 1.0f;
}

std::string FxEqDynamic::GetReport() const {
	return "DynamicEQ: f=" + std::to_string(freq_hz_) +
	       "Hz range=" + std::to_string(range_db_) +
	       "dB " + std::string(mode_ == Mode::CUT ? "cut" : "boost");
}

}  // namespace XER::Audio::FX
