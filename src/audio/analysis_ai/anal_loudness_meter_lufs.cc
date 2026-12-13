#include "anal_loudness_meter_lufs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <sstream>

namespace XER::Audio::AnalysisAI {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Energy-to-loudness constant from BS.1770-4: LUFS = -0.691 + 10*log10(E).
constexpr double kLoudnessOffset = -0.691;

// Gate thresholds of the integrated measurement.
constexpr double kAbsoluteGateLUFS = -70.0;
constexpr double kRelativeGateLU = 10.0;

// Design parameters of the two K-weighting filter stages, as published in
// the reference implementations of BS.1770 (the 48 kHz coefficient table in
// the spec is derived from these). Stage 1 is a high shelf, stage 2 the
// "RLB" high-pass.
constexpr double kShelfF0 = 1681.9744509555319;
constexpr double kShelfGainDb = 3.99984385397;
constexpr double kShelfQ = 0.7071752369554193;
constexpr double kHighPassF0 = 38.13547087602444;
constexpr double kHighPassQ = 0.5003270373238773;

}  // namespace

double LoudnessMeterLUFS::Biquad::Process(double x) {
	const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
	x2 = x1;
	x1 = x;
	y2 = y1;
	y1 = y;
	return y;
}

void LoudnessMeterLUFS::Biquad::Reset() {
	x1 = x2 = y1 = y2 = 0.0;
}

LoudnessMeterLUFS::LoudnessMeterLUFS()
	: buffer_pool_(65536, 2),
	  mutex_("loudness_meter_lufs"),
	  momentary_lufs_(0.0),
	  short_term_lufs_(0.0),
	  integrated_lufs_(0.0),
	  true_peak_dbfs_(0.0),
	  processed_blocks_(0) {
	perf_counter_.Enable();
	ConfigureFilters();
	RecomputeWindows();
	InitOversampler();
}

LoudnessMeterLUFS::~LoudnessMeterLUFS() = default;

void LoudnessMeterLUFS::SetFormat(double sample_rate, int channels) {
	XER::AsyncIO::IO::Sync::MutexWrapper::ScopedLock lock(mutex_);
	if (sample_rate <= 0.0 || channels <= 0) {
		return;
	}
	sample_rate_ = sample_rate;
	format_channels_ = channels;
	ConfigureFilters();
	RecomputeWindows();
	InitOversampler();
	energy_blocks_.clear();
	subblock_energy_ = 0.0;
	subblock_frames_ = 0;
	true_peak_lin_ = 0.0;
}

// RBJ-cookbook evaluation of the two K-weighting stages at the current
// sample rate. The bilinear transform warps the design frequency the same
// way the standard's own 48 kHz tables were produced, so the response
// matches the spec at any rate instead of only 48 kHz.
void LoudnessMeterLUFS::ConfigureFilters() {
	const double fs = sample_rate_;

	shelf_filters_.assign(static_cast<size_t>(format_channels_), Biquad{});
	hipass_filters_.assign(static_cast<size_t>(format_channels_), Biquad{});

	// Stage 1 — high shelf.
	{
		const double A = std::pow(10.0, kShelfGainDb / 40.0);
		const double w0 = 2.0 * kPi * kShelfF0 / fs;
		const double cosw0 = std::cos(w0);
		const double sinw0 = std::sin(w0);
		const double alpha = sinw0 / (2.0 * kShelfQ);
		const double sqA = std::sqrt(A);

		const double b0 = A * ((A + 1.0) + (A - 1.0) * cosw0 + 2.0 * sqA * alpha);
		const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw0);
		const double b2 = A * ((A + 1.0) + (A - 1.0) * cosw0 - 2.0 * sqA * alpha);
		const double a0 = (A + 1.0) - (A - 1.0) * cosw0 + 2.0 * sqA * alpha;
		const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw0);
		const double a2 = (A + 1.0) - (A - 1.0) * cosw0 - 2.0 * sqA * alpha;

		for (auto& f : shelf_filters_) {
			f.b0 = b0 / a0;
			f.b1 = b1 / a0;
			f.b2 = b2 / a0;
			f.a1 = a1 / a0;
			f.a2 = a2 / a0;
			f.Reset();
		}
	}

	// Stage 2 — high-pass.
	{
		const double w0 = 2.0 * kPi * kHighPassF0 / fs;
		const double cosw0 = std::cos(w0);
		const double sinw0 = std::sin(w0);
		const double alpha = sinw0 / (2.0 * kHighPassQ);

		const double b0 = (1.0 + cosw0) / 2.0;
		const double b1 = -(1.0 + cosw0);
		const double b2 = (1.0 + cosw0) / 2.0;
		const double a0 = 1.0 + alpha;
		const double a1 = -2.0 * cosw0;
		const double a2 = 1.0 - alpha;

		for (auto& f : hipass_filters_) {
			f.b0 = b0 / a0;
			f.b1 = b1 / a0;
			f.b2 = b2 / a0;
			f.a1 = a1 / a0;
			f.a2 = a2 / a0;
			f.Reset();
		}
	}
}

void LoudnessMeterLUFS::RecomputeWindows() {
	subblock_capacity_ = std::max<size_t>(1, static_cast<size_t>(sample_rate_ * 0.1));
}

double LoudnessMeterLUFS::ChannelWeight(int channel) {
	// BS.1770-4: L/R/C weight 1.0, surround pair 1.41; the LFE channel
	// (index 3 in a 5.1 layout ordering of some files) is excluded in the
	// full specification — simplified here to the common stereo/5.1 cases.
	if (channel == 3 || channel == 4) {
		return 1.41;
	}
	return 1.0;
}

double LoudnessMeterLUFS::EnergyToLUFS(double energy) {
	if (energy <= 1e-12) {
		return -70.0;  // silence floors at the absolute gate
	}
	return kLoudnessOffset + 10.0 * std::log10(energy);
}

// Polyphase decomposition of a windowed-sinc lowpass at fc = 0.2 of the
// oversampled Nyquist — passing the audible band flat while suppressing
// imaging. 8 taps per phase keeps the cost negligible for metering.
void LoudnessMeterLUFS::InitOversampler() {
	phase_coeffs_.assign(kOversample, std::vector<double>(kFirTapsPerPhase, 0.0));
	oversample_history_.assign(static_cast<size_t>(format_channels_),
		std::deque<double>(kFirTapsPerPhase, 0.0));

	const int total_taps = kOversample * kFirTapsPerPhase;
	const double fc = 0.2;  // fraction of oversampled Nyquist
	std::vector<double> full(total_taps, 0.0);
	const int mid = total_taps / 2;
	double sum = 0.0;
	for (int i = 0; i < total_taps; ++i) {
		const double x = static_cast<double>(i - mid) + 0.5;
		double sinc = 1.0;
		if (std::abs(x) > 1e-9) {
			sinc = std::sin(kPi * 2.0 * fc * x) / (kPi * 2.0 * fc * x);
		}
		// Blackman window — good stopband for a short kernel.
		const double w = 0.42 - 0.5 * std::cos(2.0 * kPi * i / (total_taps - 1)) +
			0.08 * std::cos(4.0 * kPi * i / (total_taps - 1));
		full[i] = 2.0 * fc * sinc * w;
		sum += full[i];
	}
	if (std::abs(sum) > 1e-12) {
		for (auto& v : full) {
			v /= sum;
		}
	}
	for (int phase = 0; phase < kOversample; ++phase) {
		for (int tap = 0; tap < kFirTapsPerPhase; ++tap) {
			phase_coeffs_[phase][tap] = full[phase + tap * kOversample] * kOversample;
		}
	}
}

// Feed one filtered input sample, evaluate all 4 phases, return the peak
// magnitude seen in this oversampled step.
double LoudnessMeterLUFS::OversampledPeak(int channel, double filtered_sample) {
	if (channel < 0 || channel >= static_cast<int>(oversample_history_.size())) {
		return std::abs(filtered_sample);
	}
	auto& hist = oversample_history_[static_cast<size_t>(channel)];
	hist.push_front(filtered_sample);
	if (hist.size() > static_cast<size_t>(kFirTapsPerPhase)) {
		hist.pop_back();
	}
	double peak = 0.0;
	for (int phase = 0; phase < kOversample; ++phase) {
		double acc = 0.0;
		for (int tap = 0; tap < kFirTapsPerPhase && tap < static_cast<int>(hist.size()); ++tap) {
			acc += phase_coeffs_[phase][tap] * hist[static_cast<size_t>(tap)];
		}
		peak = std::max(peak, std::abs(acc));
	}
	return peak;
}

// Mean-square energy over the newest window_blocks 100 ms sub-blocks,
// converted to LUFS. Momentary uses 4 blocks (400 ms), short-term 30 (3 s).
double LoudnessMeterLUFS::WindowEnergyLUFS(size_t window_blocks) const {
	if (energy_blocks_.empty()) {
		return -70.0;
	}
	const size_t count = std::min(window_blocks, energy_blocks_.size());
	double energy = 0.0;
	auto it = energy_blocks_.rbegin();
	for (size_t i = 0; i < count; ++i, ++it) {
		energy += *it;
	}
	return EnergyToLUFS(energy / static_cast<double>(count));
}

// Integrated loudness with the two-stage BS.1770 gate, in the energy
// domain: each 400 ms block (4 consecutive sub-blocks) is a candidate.
void LoudnessMeterLUFS::UpdateIntegrated() {
	if (energy_blocks_.size() < 4) {
		integrated_lufs_ = momentary_lufs_;
		return;
	}
	std::vector<double> block_energies;
	for (size_t i = 0; i + 4 <= energy_blocks_.size(); ++i) {
		double e = 0.0;
		for (size_t j = 0; j < 4; ++j) {
			e += energy_blocks_[i + j];
		}
		block_energies.push_back(e / 4.0);
	}

	// Absolute gate at -70 LUFS.
	std::vector<double> gated;
	for (double e : block_energies) {
		if (EnergyToLUFS(e) > kAbsoluteGateLUFS) {
			gated.push_back(e);
		}
	}
	if (gated.empty()) {
		integrated_lufs_ = kAbsoluteGateLUFS;
		return;
	}

	// Relative gate: 10 LU below the ungated mean of the abs-gated blocks.
	double mean = std::accumulate(gated.begin(), gated.end(), 0.0) /
		static_cast<double>(gated.size());
	const double rel_gate_energy = std::pow(10.0, (EnergyToLUFS(mean) - kRelativeGateLU - kLoudnessOffset) / 10.0);

	double gated_energy = 0.0;
	size_t gated_count = 0;
	for (double e : gated) {
		if (e >= rel_gate_energy) {
			gated_energy += e;
			++gated_count;
		}
	}
	if (gated_count == 0) {
		integrated_lufs_ = EnergyToLUFS(mean);
		return;
	}
	integrated_lufs_ = EnergyToLUFS(gated_energy / static_cast<double>(gated_count));
}

bool LoudnessMeterLUFS::ProcessBlock(const float* interleaved_audio, size_t frame_count, int channels) {
	if (interleaved_audio == nullptr || frame_count == 0 || channels <= 0) {
		return false;
	}

	XER::AsyncIO::IO::Sync::MutexWrapper::ScopedLock lock(mutex_);
	perf_counter_.StartCounter("lufs_process");

	if (channels != format_channels_) {
		// Channel count drives the weighting — reconfigure transparently.
		format_channels_ = channels;
		ConfigureFilters();
		InitOversampler();
	}

	for (size_t frame = 0; frame < frame_count; ++frame) {
		double weighted_squares = 0.0;
		for (int ch = 0; ch < channels; ++ch) {
			const double raw = interleaved_audio[frame * static_cast<size_t>(channels) + ch];
			double filtered = raw;
			if (static_cast<size_t>(ch) < shelf_filters_.size()) {
				filtered = shelf_filters_[static_cast<size_t>(ch)].Process(filtered);
				filtered = hipass_filters_[static_cast<size_t>(ch)].Process(filtered);
			}
			weighted_squares += ChannelWeight(ch) * filtered * filtered;

			const double tp = OversampledPeak(ch, filtered);
			true_peak_lin_ = std::max(true_peak_lin_, std::max(tp, std::abs(filtered)));
		}

		subblock_energy_ += weighted_squares;
		++subblock_frames_;

		if (subblock_frames_ >= subblock_capacity_) {
			// Per-sub-block energy is the time average of weighted squares.
			energy_blocks_.push_back(subblock_energy_ / static_cast<double>(subblock_frames_));
			if (energy_blocks_.size() > kMaxEnergyBlocks) {
				energy_blocks_.pop_front();
			}
			subblock_energy_ = 0.0;
			subblock_frames_ = 0;

			momentary_lufs_ = WindowEnergyLUFS(4);
			short_term_lufs_ = WindowEnergyLUFS(30);
			UpdateIntegrated();
			loudness_history_.push_back(momentary_lufs_);
			if (loudness_history_.size() > 120) {
				loudness_history_.erase(loudness_history_.begin());
			}
		}
	}

	true_peak_dbfs_ = 20.0 * std::log10(std::max(true_peak_lin_, 1e-9));

	auto buffer = buffer_pool_.AcquireBuffer();
	if (buffer != nullptr && !buffer->data.empty()) {
		const size_t sample_count = frame_count * static_cast<size_t>(channels);
		const size_t copy_bytes = std::min(buffer->data.size(), sample_count * sizeof(float));
		std::memcpy(buffer->data.data(), interleaved_audio, copy_bytes);
		buffer->used_bytes = copy_bytes;
		buffer_pool_.ReleaseBuffer(buffer);
	}

	++processed_blocks_;
	perf_counter_.StopCounter("lufs_process");
	return true;
}

void LoudnessMeterLUFS::Reset() {
	XER::AsyncIO::IO::Sync::MutexWrapper::ScopedLock lock(mutex_);
	loudness_history_.clear();
	momentary_lufs_ = 0.0;
	short_term_lufs_ = 0.0;
	integrated_lufs_ = 0.0;
	true_peak_dbfs_ = 0.0;
	true_peak_lin_ = 0.0;
	processed_blocks_ = 0;
	energy_blocks_.clear();
	subblock_energy_ = 0.0;
	subblock_frames_ = 0;
	for (auto& f : shelf_filters_) {
		f.Reset();
	}
	for (auto& f : hipass_filters_) {
		f.Reset();
	}
	for (auto& h : oversample_history_) {
		std::fill(h.begin(), h.end(), 0.0);
	}
}

std::string LoudnessMeterLUFS::GetReport() const {
	std::ostringstream out;
	out << "Loudness report (BS.1770-4)\n"
	    << "  momentary:  " << momentary_lufs_ << " LUFS\n"
	    << "  short-term: " << short_term_lufs_ << " LUFS\n"
	    << "  integrated: " << integrated_lufs_ << " LUFS\n"
	    << "  true peak:  " << true_peak_dbfs_ << " dBTP\n"
	    << "  blocks:     " << processed_blocks_;
	return out.str();
}

}  // namespace XER::Audio::AnalysisAI
