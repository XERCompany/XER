#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "async_io/log_and_debug/io_perf_counter.h"

namespace XER::Audio::AnalysisAI {

// Threading contract (Ross Bencina rules): ProcessBlock runs on the
// real-time audio thread and never locks, allocates pool memory, or
// copies the input. SetFormat/Reset must be called from the control
// thread before processing starts — not concurrently — and the meter
// getters may be read from any thread; they publish once per 100 ms
// sub-block and a torn read is at most one block stale, the standard
// metering trade-off.
// Loudness meter implementing ITU-R BS.1770-4 / EBU R128 semantics:
//
//   - K-weighting per channel: the two-stage pre-filter defined by the
//     standard (high-shelf +4 dB @ ~1.68 kHz, then a high-pass @ ~38 Hz),
//     coefficients recomputed for the actual sample rate via the bilinear
//     transform with the published filter parameters (the fixed 48 kHz
//     coefficient tables are wrong at any other rate).
//   - Momentary loudness: mean square over a sliding 400 ms window.
//   - Short-term loudness: mean square over a sliding 3 s window.
//   - Integrated loudness: 400 ms blocks stepped every 100 ms, with the
//     two-stage gate of the standard — an absolute gate at -70 LUFS and a
//     relative gate 10 LU below the ungated mean — computed in the energy
//     domain (a plain average of per-block LUFS values is NOT the same
//     quantity and overestimates quiet material).
//   - Channel weights: channels 0-2 at 1.0, channels 3/4 (surrounds) at
//     1.41, LFE excluded per BS.1770.
//   - True peak: 4x polyphase FIR oversampling per channel before peak
//     detection. Sample peak and true peak differ by up to several dB on
//     inter-sample peaks; BS.1770-4 mandates oversampled measurement.
//
// The meter is format-agnostic until SetFormat() is called; without it a
// 48 kHz layout is assumed. Call SetFormat() whenever the input rate or
// channel count changes — filter state is reset because K-weighting is
// rate-dependent.
class LoudnessMeterLUFS {
public:
	LoudnessMeterLUFS();
	~LoudnessMeterLUFS();

	void SetFormat(double sample_rate, int channels);

	bool ProcessBlock(const float* interleaved_audio, size_t frame_count, int channels);
	void Reset();

	double GetMomentaryLUFS() const { return momentary_lufs_; }
	double GetShortTermLUFS() const { return short_term_lufs_; }
	double GetIntegratedLUFS() const { return integrated_lufs_; }
	double GetTruePeakDBFS() const { return true_peak_dbfs_; }
	uint64_t GetProcessedBlocks() const { return processed_blocks_; }
	const std::vector<double>& GetHistory() const { return loudness_history_; }
	std::string GetReport() const;

private:
	struct Biquad {
		double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
		double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
		double Process(double x);
		void Reset();
	};

	void ConfigureFilters();
	void RecomputeWindows();
	double WindowEnergyLUFS(size_t window_blocks) const;
	void UpdateIntegrated();

	XER::AsyncIO::IO::LogDebug::PerformanceCounter perf_counter_;
	std::vector<double> loudness_history_;
	double momentary_lufs_;
	double short_term_lufs_;
	double integrated_lufs_;
	double true_peak_dbfs_;
	uint64_t processed_blocks_;

	double sample_rate_ = 48000.0;
	int format_channels_ = 2;

	// K-weighting state per channel: shelf then high-pass, cascaded.
	std::vector<Biquad> shelf_filters_;
	std::vector<Biquad> hipass_filters_;

	// Sub-block accumulator: the standard works on 100 ms steps. The
	// current partially-filled sub-block accumulates weighted energy here.
	double subblock_energy_ = 0.0;
	size_t subblock_frames_ = 0;
	size_t subblock_capacity_ = 0;  // frames per 100 ms at sample_rate_

	// Completed per-100ms channel-summed weighted energies, oldest first.
	std::deque<double> energy_blocks_;
	static constexpr size_t kMaxEnergyBlocks = 4096;

	// True-peak measurement: 4x polyphase oversampler. kOversample phases,
	// each phase a windowed-sinc FIR of kFirTapsPerPhase taps.
	static constexpr int kOversample = 4;
	static constexpr int kFirTapsPerPhase = 8;
	std::vector<std::vector<double>> phase_coeffs_;  // [phase][tap]
	std::vector<std::deque<double>> oversample_history_;  // per channel
	double true_peak_lin_ = 0.0;

	static double EnergyToLUFS(double energy);
	static double ChannelWeight(int channel);
	void InitOversampler();
	double OversampledPeak(int channel, double filtered_sample);
};

}  // namespace XER::Audio::AnalysisAI
