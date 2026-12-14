#include "audio_clock_sync.h"

#include <algorithm>
#include <numeric>

namespace XER::Audio::Core {

AudioClockSync::AudioClockSync()
    : initialized_(false), drift_percentage_(0.0) {
    clock_info_ = ClockInfo{ClockSource::INTERNAL, 0, 0, 0, false};
}

AudioClockSync::~AudioClockSync() {}

bool AudioClockSync::Initialize(int sample_rate, ClockSource source) {
    clock_info_.sample_rate = sample_rate;
    clock_info_.source = source;
    clock_info_.frame_position = 0;
    clock_info_.timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    clock_info_.is_locked = true;
    
    initialized_ = true;
    return true;
}

void AudioClockSync::UpdateClock(int64_t frame_position) {
    if (!initialized_) return;
    
    clock_info_.frame_position = frame_position;
    clock_info_.timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    
    frame_history_.push_back(frame_position);
    timestamp_history_.push_back(clock_info_.timestamp_ns);
    if (frame_history_.size() > 100) {
        frame_history_.erase(frame_history_.begin());
        timestamp_history_.erase(timestamp_history_.begin());
    }
    
    UpdateDrift();
}

bool AudioClockSync::SyncToExternal(int64_t external_position, int64_t external_timestamp_ns) {
    (void)external_timestamp_ns;
    if (!initialized_) return false;

    const int64_t drift = external_position - clock_info_.frame_position;

    // Only a catastrophic loss of sync (seconds of error) justifies a
    // hard position snap — anything smaller is absorbed continuously.
    if (std::abs(drift) > clock_info_.sample_rate * 2) {
        clock_info_.frame_position = external_position;
        pi_integral_ = 0.0;
    }

    // PI controller over the position error. The proportional term
    // reacts to present drift; the integral term learns the persistent
    // rate offset (the actual clock skew, e.g. the 44.1k card really
    // running at 44099.6). Gains are deliberately tiny — the loop
    // bandwidth must stay well below audible modulation rates, the
    // classic trade of clock recovery: slower convergence for zero
    // audible wow. Position error in frames, normalized by rate.
    const double err = static_cast<double>(drift) /
        static_cast<double>(clock_info_.sample_rate);
    pi_integral_ += err * 1e-6;
    pi_integral_ = std::clamp(pi_integral_, -500e-6, 500e-6);
    const double correction = err * 1e-4 + pi_integral_;
    correction_ratio_ = 1.0 + std::clamp(correction, -0.005, 0.005);
    clock_info_.is_locked = std::abs(drift) < clock_info_.sample_rate / 2;

    return clock_info_.is_locked;
}

double AudioClockSync::GetCurrentTime() const {
    if (clock_info_.sample_rate <= 0) return 0.0;
    return static_cast<double>(clock_info_.frame_position) / clock_info_.sample_rate;
}

bool AudioClockSync::CheckClockLock() const {
    return clock_info_.is_locked && initialized_;
}

bool AudioClockSync::CalculateSampleRateRatio(int source_rate, int target_rate, double& ratio) {
    if (source_rate <= 0 || target_rate <= 0) {
        return false;
    }
    
    ratio = static_cast<double>(target_rate) / static_cast<double>(source_rate);
    return true;
}

void AudioClockSync::UpdateDrift() {
    // Least-squares slope of frame position against wall time: this is
    // the ONLY quantity that measures true clock rate, since it is
    // immune to the irregular cadence at which UpdateClock happens to
    // be called. The old heuristic (deviation from one frame per
    // update) measured the caller's loop period, not the clock.
    const size_t n = frame_history_.size();
    if (n < 10 || clock_info_.sample_rate <= 0) return;

    double sum_t = 0.0, sum_f = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sum_t += static_cast<double>(timestamp_history_[i]);
        sum_f += static_cast<double>(frame_history_[i]);
    }
    const double mean_t = sum_t / n;
    const double mean_f = sum_f / n;
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double dt = static_cast<double>(timestamp_history_[i]) - mean_t;
        num += dt * (static_cast<double>(frame_history_[i]) - mean_f);
        den += dt * dt;
    }
    if (den <= 0.0) return;
    // Slope in frames per nanosecond → frames per second → ratio.
    const double measured_rate = num / den * 1e9;
    measured_ratio_ = measured_rate / static_cast<double>(clock_info_.sample_rate);
    drift_percentage_ = (measured_ratio_ - 1.0) * 100.0;
}

}  // namespace XER::Audio::Core
