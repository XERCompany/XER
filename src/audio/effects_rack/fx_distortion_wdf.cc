#include "fx_distortion_wdf.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"
#include "../dsp_algorithms/dsp_lambert_w.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxDistortionWdf::FxDistortionWdf() {
	UpdateConstants();
}
FxDistortionWdf::~FxDistortionWdf() = default;

bool FxDistortionWdf::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	oversampler_ready_ = oversampler_.Initialize(4, sample_rate);
	return true;
}

void FxDistortionWdf::SetSaturationCurrent(float is) {
	is_ = std::max(1e-12f, is);
	UpdateConstants();
}
void FxDistortionWdf::SetEmissionCoefficient(float n) {
	nvt_ = 0.02585f * std::clamp(n, 1.0f, 2.5f);
	UpdateConstants();
}
void FxDistortionWdf::SetPortResistance(float ohms) {
	port_r_ = std::max(1.0f, ohms);
	UpdateConstants();
}
void FxDistortionWdf::SetDrive(float drive) { drive_ = std::max(0.1f, drive); }
void FxDistortionWdf::SetMix(float wet) { mix_ = std::clamp(wet, 0.0f, 1.0f); }
void FxDistortionWdf::SetOutputGain(float gain) { output_gain_ = std::max(0.0f, gain); }
void FxDistortionWdf::SetOversampling(bool enabled) { oversampling_enabled_ = enabled; }

float FxDistortionWdf::GetLatencySamples() const {
	return (oversampling_enabled_ && oversampler_ready_)
		? oversampler_.GetLatencySamples()
		: 0.0f;
}

void FxDistortionWdf::UpdateConstants() {
	r_is_ = port_r_ * is_;
	two_r_is_ = 2.0f * r_is_;
	two_nvt_ = 2.0f * nvt_;
	inv_nvt_ = 1.0f / nvt_;
	log_r_is_over_nvt_ = std::log(r_is_ / nvt_);
}

float FxDistortionWdf::WaveDiode(float a) const {
	// b = sgn(a) · [|a| + 2R·Is − 2nVt·W(z)],
	// z = (RIs/nVt) · exp((RIs+|a|)/nVt)
	// The exponent overflows float for large |a|, so evaluate W in
	// the log domain: ln z = ln(RIs/nVt) + (RIs+|a|)/nVt. For large
	// ln z the asymptotic expansion W ≈ L − lnL + lnL/L is exact to
	// float precision well before exp(L) would overflow.
	const float absa = std::fabs(a);
	const float log_z = log_r_is_over_nvt_ + (r_is_ + absa) * inv_nvt_;
	float w;
	if (log_z < 60.0f) {
		w = DSP::LambertW0(std::exp(log_z));
	} else {
		const float ll = std::log(log_z);
		w = log_z - ll + ll / log_z;
	}
	const float b_mag = absa + two_r_is_ - two_nvt_ * w;
	return (a < 0.0f) ? -b_mag : b_mag;
}

bool FxDistortionWdf::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float dry = 1.0f - mix_;
	const float drive = drive_;
	const bool os = oversampling_enabled_ && oversampler_ready_;
	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];
		auto clip = [&](float v) {
			// Scale float audio into the diode voltage range: the knee
			// sits at tens of millivolts times the emission coefficient,
			// so the drive maps full-scale audio onto volts-level swing.
			const float a = v * drive * 0.1f;
			const float b = WaveDiode(a);
			// Reflected wave minus incident leaves the nonlinear part;
			// normalize back to a musically useful range.
			return (b - a) * 2.0f;
		};
		const float wet = os ? oversampler_.Process(sample, clip) : clip(sample);
		output[i] = (sample * dry + wet * mix_) * output_gain_;
	}
	return true;
}

void FxDistortionWdf::Reset() {
	oversampler_.Reset();
}

std::string FxDistortionWdf::GetReport() const {
	return "WdfDiodeClipper: Is=" + std::to_string(is_) +
		" nVt=" + std::to_string(nvt_) +
		" R=" + std::to_string(port_r_) +
		" drive=" + std::to_string(drive_);
}

} // namespace XER::Audio::FX
