#pragma once

// Oversampling wrapper for nonlinear processing stages.
//
// Nonlinear waveshapers (tube/tape saturation, distortion, wavefolding,
// rectification in enhancers) generate harmonics far above the input
// band. At the base sample rate anything above Nyquist folds back as
// inharmonic aliasing — the harshness that separates digital distortion
// from analog. Running the nonlinearity at 2x/4x pushes the fold-back
// point up and out; an anti-imaging lowpass before decimation removes
// the ultrasonic content so it never folds.
//
// Design validated across implementations (JUCE dsp::Oversampling,
// NeuralAmpModeler, quiver-dsp): halfband-ish windowed-sinc FIR in
// polyphase arrangement for both interpolation and decimation, linear
// phase. The latency introduced is the filter group delay — callers in
// latency-sensitive paths should report it through GetLatencySamples.
//
// RT contract: allocation-free after Initialize; the per-sample
// Process<Factor> path is branch-light and suitable for audio threads.

#include <cstddef>
#include <vector>
#include <algorithm>

namespace XER::Audio::DSP {

class Oversampler {
public:
	Oversampler();
	~Oversampler();

	// factor: 2 or 4. sample_rate: base rate.
	bool Initialize(int factor, float sample_rate);

	// Upsample one base-rate sample into the oversampled buffer,
	// run the nonlinear stage per oversampled sample through the
	// callback, decimate back to one output sample.
	// Usage:
	//   float y = oversampler.Process(x, [](float v) { return std::tanh(v); });
	template <typename NonlinFn>
	float Process(float input, NonlinFn&& nonlin) {
		if (factor_ == 2) {
			return ProcessImpl<2>(input, nonlin);
		}
		return ProcessImpl<4>(input, nonlin);
	}

	int GetFactor() const { return factor_; }
	// Group delay of the up/down pair in base-rate samples.
	float GetLatencySamples() const { return latency_base_samples_; }
	void Reset();

private:
	template <int Factor, typename NonlinFn>
	float ProcessImpl(float input, NonlinFn&& nonlin) {
		const int taps = static_cast<int>(fir_.size());
		float output = 0.0f;
		for (int k = 0; k < Factor; ++k) {
			// Zero-stuffing loses Factor energy; amplitude correction
			// restores the passband level through the interpolator.
			history_[hist_pos_] =
				(k == 0) ? input * static_cast<float>(Factor) : 0.0f;
			hist_pos_ = (hist_pos_ + 1) % history_.size();

			// Interpolation convolution at this os position.
			float os = 0.0f;
			size_t idx = hist_pos_;
			for (int t = 0; t < taps; ++t) {
				idx = (idx == 0) ? history_.size() - 1 : idx - 1;
				os += fir_[t] * history_[idx];
			}

			const float nl = nonlin(os);
			nl_history_[nl_pos_] = nl;
			nl_pos_ = (nl_pos_ + 1) % nl_history_.size();

			// Decimation convolution only at the output position.
			if (k == Factor - 1) {
				float acc = 0.0f;
				size_t didx = nl_pos_;
				for (int t = 0; t < taps; ++t) {
					didx = (didx == 0) ? nl_history_.size() - 1 : didx - 1;
					acc += fir_[t] * nl_history_[didx];
				}
				output = acc;
			}
		}
		return output;
	}

	int factor_ = 0;
	float sample_rate_ = 48000.0f;
	float latency_base_samples_ = 0.0f;

	// Windowed-sinc FIR coefficients (shared by interpolation and
	// decimation — same cutoff, symmetric design).
	std::vector<float> fir_;
	int fir_half_len_ = 0;  // (taps-1)/2, the group delay in os samples

	// Oversampled-rate delay lines for the clean and nonlinear streams.
	std::vector<float> history_;
	std::vector<float> nl_history_;
	size_t hist_pos_ = 0;
	size_t nl_pos_ = 0;
	int phase_ = 0;
};

} // namespace XER::Audio::DSP
