#include "dsp_filter_svf_tpt.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::DSP {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

TptStateVariableFilter::TptStateVariableFilter() {
	UpdateCoefficients();
}

TptStateVariableFilter::~TptStateVariableFilter() = default;

bool TptStateVariableFilter::Configure(float sample_rate, float cutoff_hz,
                                       float resonance_q) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	cutoff_hz_ = std::clamp(cutoff_hz, 10.0f, sample_rate * 0.49f);
	q_ = std::clamp(resonance_q, 0.1f, 30.0f);
	UpdateCoefficients();
	return true;
}

void TptStateVariableFilter::SetCutoff(float cutoff_hz) {
	cutoff_hz_ = std::clamp(cutoff_hz, 10.0f, sample_rate_ * 0.49f);
	UpdateCoefficients();
}

void TptStateVariableFilter::SetResonance(float resonance_q) {
	q_ = std::clamp(resonance_q, 0.1f, 30.0f);
}

void TptStateVariableFilter::UpdateCoefficients() {
	g_ = std::tan(kPi * cutoff_hz_ / sample_rate_);
}

void TptStateVariableFilter::ProcessSample(float input, float* lowpass,
                                           float* bandpass,
                                           float* highpass) {
	// Zavalishin TPT SVF. k = 1/Q is the feedback gain around the
	// first integrator; the delay-free loop through both integrators
	// is solved algebraically:
	//
	//   hp = (u - k*s1 - g*s1 - s2) / (1 + g*(g + k))
	//   bp = g*hp + s1
	//   lp = g*bp + s2
	//
	// followed by the trapezoidal integrator state updates
	// s += g*(input + output) - s  i.e. the state carries the
	// previous input/output pair implicitly.
	const float k = 1.0f / q_;
	const float denom = 1.0f + g_ * (g_ + k);
	const float hp = (input - k * integrator1_ - g_ * integrator1_ -
	                  integrator2_) /
	                 denom;
	const float bp = g_ * hp + integrator1_;
	const float lp = g_ * bp + integrator2_;

	// Trapezoidal integrator state update: v = g*hp is the input to
	// the first integrator; the state accumulates input + output.
	integrator1_ = 2.0f * bp - integrator1_;
	integrator2_ = 2.0f * lp - integrator2_;

	if (lowpass) *lowpass = lp;
	if (bandpass) *bandpass = bp;
	if (highpass) *highpass = hp;
}

float TptStateVariableFilter::ProcessLowpass(float input) {
	float lp = 0.0f;
	ProcessSample(input, &lp, nullptr, nullptr);
	return lp;
}

float TptStateVariableFilter::ProcessBandpass(float input) {
	float bp = 0.0f;
	ProcessSample(input, nullptr, &bp, nullptr);
	return bp;
}

float TptStateVariableFilter::ProcessHighpass(float input) {
	float hp = 0.0f;
	ProcessSample(input, nullptr, nullptr, &hp);
	return hp;
}

float TptStateVariableFilter::ProcessNotch(float input) {
	float lp = 0.0f, hp = 0.0f;
	ProcessSample(input, &lp, nullptr, &hp);
	return lp + hp;
}

void TptStateVariableFilter::Reset() {
	integrator1_ = 0.0f;
	integrator2_ = 0.0f;
}

} // namespace XER::Audio::DSP
