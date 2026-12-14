#include "fx_dynamics_opto.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}
float CoeffForMs(float ms, float sample_rate) {
	return std::exp(-1.0f / (ms * 0.001f * sample_rate));
}
}

FxDynamicsOpto::FxDynamicsOpto() = default;
FxDynamicsOpto::~FxDynamicsOpto() = default;

bool FxDynamicsOpto::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxDynamicsOpto::SetPeakReduction(float amount) {
	peak_reduction_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxDynamicsOpto::SetGainDb(float db) {
	gain_db_ = std::clamp(db, -10.0f, 40.0f);
}
void FxDynamicsOpto::SetLimitCompress(float v) {
	limit_compress_ = std::clamp(v, 0.0f, 1.0f);
}

bool FxDynamicsOpto::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// Detector: a fast-but-not-instantaneous envelope, ~10ms — the
	// photocell never tracked cycles, it read energy.
	const float env_atk = CoeffForMs(0.4f, sample_rate_);
	const float env_rel = CoeffForMs(10.0f, sample_rate_);
	// Cell time constants: attack 10 ms nominal but fast for strong
	// light, release two-stage. First stage 60 ms to the half point,
	// memory-dependent tail up to several seconds — documented T4B
	// behavior.
	const float cell_atk = CoeffForMs(10.0f, sample_rate_);
	const float cell_rel_fast = CoeffForMs(60.0f, sample_rate_);
	// Memory charge/discharge: charges in ~1 s of compression, holds
	// the slow release tail.
	const float mem_atk = CoeffForMs(1000.0f, sample_rate_);
	const float mem_rel = CoeffForMs(5000.0f, sample_rate_);
	// Ratio: soft compress ~3:1 blending toward ~8:1 in limit mode —
	// the hardware's compress/limit switch was continuous in feel even
	// where it was a switch in fact.
	const float ratio = 3.0f + limit_compress_ * 5.0f;
	// Implicit low fixed threshold — the gain knob IS the threshold.
	const float threshold = 0.15f;
	const float out_gain = DbToLin(gain_db_);

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];
		const float mag = std::fabs(x);
		const float ec = (mag > env_) ? env_atk : env_rel;
		env_ = mag + (env_ - mag) * ec;

		// Target cell conductance: how far the envelope sits over the
		// implicit threshold, soft-kneed by the sheer size of the input
		// scaling, scaled by the user's peak reduction amount.
		float over = (env_ / threshold) - 1.0f;
		over = std::max(over, 0.0f);
		// Gentle soft-knee compression curve: logarithmic-ish rather
		// than a hard ratio — the cell is the knee.
		const float drive = over / (1.0f + over * (ratio - 1.0f) / ratio);
		const float target_gr = drive * peak_reduction_;

		// Cell response: fast toward more reduction, memory-dependent
		// recovery. Deep or sustained reduction charges the memory,
		// which stretches the second-stage release tail.
		if (target_gr > cell_gr_) {
			cell_gr_ = target_gr + (cell_gr_ - target_gr) * cell_atk;
			cell_memory_ = cell_gr_ + (cell_memory_ - cell_gr_) * mem_atk;
		} else {
			// Release: start fast, transition into the memory-scaled
			// slow tail as the cell relaxes. Memory of 0.3+ sustains
			// seconds-long tails, exactly the vocal leveling signature.
			const float tail_scale = 1.0f + cell_memory_ * 20.0f;
			const float slow = std::pow(cell_rel_fast, 1.0f / tail_scale);
			// Blend fast/slow by how deep the cell still is.
			const float blend = std::clamp(cell_gr_ * 3.0f, 0.0f, 1.0f);
			const float rc = slow * blend + cell_rel_fast * (1.0f - blend);
			cell_gr_ = target_gr + (cell_gr_ - target_gr) * rc;
			cell_memory_ *= mem_rel;
		}

		// Cell conductance to gain: up to ~20 dB of reduction at full
		// drive — the opto range.
		const float gr_db = cell_gr_ * 20.0f;
		const float g = DbToLin(-gr_db);
		output[i] = x * g * out_gain;
	}
	return true;
}

void FxDynamicsOpto::Reset() {
	cell_gr_ = 0.0f;
	cell_memory_ = 0.0f;
	env_ = 0.0f;
}

std::string FxDynamicsOpto::GetReport() const {
	return "Opto: reduction=" + std::to_string(peak_reduction_);
}

}  // namespace XER::Audio::FX
