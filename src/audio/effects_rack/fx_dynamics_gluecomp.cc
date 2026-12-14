#include "fx_dynamics_gluecomp.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}
float LinToDb(float lin) {
	return 20.0f * std::log10(std::max(lin, 1.0e-8f));
}
float CoeffForMs(float ms, float sample_rate) {
	return std::exp(-1.0f / (ms * 0.001f * sample_rate));
}
}

FxDynamicsGlueComp::FxDynamicsGlueComp() = default;
FxDynamicsGlueComp::~FxDynamicsGlueComp() = default;

bool FxDynamicsGlueComp::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	if (sidechain_hp_hz_ > 0.0f) {
		// Project primitive: high-pass shelf of the detector chain.
		sc_hp_.Configure(DSP::BiquadType::HighPass, sample_rate, sidechain_hp_hz_, 0.70710678f);
		sc_hp_enabled_ = true;
	}
	return true;
}

void FxDynamicsGlueComp::SetThresholdDb(float db) {
	threshold_db_ = std::clamp(db, -60.0f, 0.0f);
}
void FxDynamicsGlueComp::SetRatio(float ratio) {
	ratio_ = std::clamp(ratio, 1.0f, 20.0f);
}
void FxDynamicsGlueComp::SetAttack(Attack attack) {
	attack_ = attack;
}
void FxDynamicsGlueComp::SetReleaseMs(float ms) {
	release_ms_ = std::clamp(ms, 50.0f, 2000.0f);
}
void FxDynamicsGlueComp::SetAutoRelease(bool enabled) {
	auto_release_ = enabled;
}
void FxDynamicsGlueComp::SetKneeDb(float db) {
	knee_db_ = std::clamp(db, 0.0f, 24.0f);
}
void FxDynamicsGlueComp::SetMakeupDb(float db) {
	makeup_db_ = std::clamp(db, 0.0f, 24.0f);
}
void FxDynamicsGlueComp::SetSidechainHpHz(float hz) {
	sidechain_hp_hz_ = std::clamp(hz, 0.0f, 500.0f);
	// Reconfigure on the fly when already initialised.
	if (sample_rate_ > 0.0f) {
		if (hz <= 0.0f) {
			sc_hp_enabled_ = false;
		} else {
			sc_hp_.Configure(DSP::BiquadType::HighPass, sample_rate_, sidechain_hp_hz_, 0.70710678f);
			sc_hp_enabled_ = true;
		}
	}
}
void FxDynamicsGlueComp::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}
void FxDynamicsGlueComp::SetTopology(Topology topology) {
	topology_ = topology;
}

float FxDynamicsGlueComp::SampleToMs(Attack a) const {
	switch (a) {
		case Attack::FAST_3MS: return 3.0f;
		case Attack::SLOW_30MS: return 30.0f;
		case Attack::NORMAL_10MS:
		default: return 10.0f;
	}
}

bool FxDynamicsGlueComp::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float attack_ms = SampleToMs(attack_);
	const float atk_c = CoeffForMs(attack_ms, sample_rate_);
	const float dt = 1.0f / sample_rate_;
	const float env_c = CoeffForMs(10.0f, sample_rate_);
	const float env_slow_c = CoeffForMs(80.0f, sample_rate_);
	const float dry = 1.0f - mix_;
	const float makeup = DbToLin(makeup_db_);

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];
		// Detector: optional high-passed copy of the signal. Stereo
		// linking is inherent — the caller feeds interleaved channels
		// through one detector state per instance in the typical rack
		// wiring, matching the console behaviour of a single shared
		// sidechain.
		// Feedback topology: the detector listens to the previously
		// computed output sample instead of the input — the one-sample
		// delay makes the loop computable and is inaudible at detector
		// timescales. Post-gain listening self-limits the reduction:
		// as gain drops, so does the detected level, which softens the
		// effective ratio exactly like the analog feedback path.
		float det_source = x;
		if (topology_ == Topology::FEEDBACK) {
			det_source = feedback_sample_;
		}
		float det = det_source;
		if (sc_hp_enabled_) {
			det = sc_hp_.ProcessSample(det_source);
		}
		const float mag = std::fabs(det);
		env_fast_ += (mag - env_fast_) * (1.0f - env_c);
		env_slow_ += (mag - env_slow_) * (1.0f - env_slow_c);
		// RMS-flavoured detection: average of the two envelope speeds.
		const float level = 0.5f * (env_fast_ + env_slow_);
		const float level_db = LinToDb(level + 1.0e-8f);

		// Static curve with knee, same quadratic formulation as the
		// utility compressor but tuned for bus ratios.
		float over_db = level_db - threshold_db_;
		float gr_db = 0.0f;
		const float half_knee = knee_db_ * 0.5f;
		if (knee_db_ > 0.0f && over_db > -half_knee && over_db < half_knee) {
			const float t = (over_db + half_knee) / knee_db_;
			gr_db = (1.0f - 1.0f / ratio_) * t * t * knee_db_;
		} else if (over_db >= half_knee || knee_db_ <= 0.0f) {
			if (over_db > 0.0f) {
				gr_db = (1.0f - 1.0f / ratio_) * over_db;
			}
		}

		// Auto release: track peak spacing through the fast envelope —
		// dense transient material shortens recovery, sparse material
		// stretches it. Window clamps 100ms..1.2s, the console range.
		float rel_ms = release_ms_;
		if (auto_release_) {
			time_in_sec_ += dt;
			if (gr_db > 3.0f && last_peak_time_ <= 0.0f) {
				last_peak_time_ = time_in_sec_;
			} else if (gr_db > 3.0f && last_peak_time_ > 0.0f) {
				const float spacing_ms = (time_in_sec_ - last_peak_time_) * 1000.0f;
				last_peak_time_ = time_in_sec_;
				if (spacing_ms > 20.0f && spacing_ms < 3000.0f) {
					auto_release_ms_ = std::clamp(spacing_ms * 0.5f, 100.0f, 1200.0f);
				}
			}
			rel_ms = auto_release_ms_;
		}

		// Gain smoothing: attack when reduction deepens, release when it
		// recovers — classic branching detector cascade.
		const float target = DbToLin(-gr_db);
		const float coeff = (target < gain_lin_) ? atk_c : CoeffForMs(rel_ms, sample_rate_);
		gain_lin_ = target + (gain_lin_ - target) * coeff;

		const float wet = x * gain_lin_ * makeup;
		output[i] = x * dry + wet * mix_;
		feedback_sample_ = output[i];
	}
	return true;
}

void FxDynamicsGlueComp::Reset() {
	env_fast_ = 0.0f;
	env_slow_ = 0.0f;
	gain_lin_ = 1.0f;
	last_peak_time_ = 0.0f;
	time_in_sec_ = 0.0f;
	auto_release_ms_ = release_ms_;
	sc_hp_.Reset();
	feedback_sample_ = 0.0f;
}

std::string FxDynamicsGlueComp::GetReport() const {
	return "GlueComp: thr=" + std::to_string(threshold_db_) +
	       "dB ratio=" + std::to_string(ratio_) +
	       (auto_release_ ? " auto-release" : "");
}

}  // namespace XER::Audio::FX
