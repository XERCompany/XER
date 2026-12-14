#pragma once

#include <cstdint>
#include <chrono>
#include <vector>

// Defensive: if a TU defined the Win32 `GetCurrentTime()` macro before
// including this header, the member below would be silently renamed.
#undef GetCurrentTime

namespace XER::Audio::Core {

// Clock source types
enum class ClockSource {
    INTERNAL,
    EXTERNAL,
    NETWORK
};

struct ClockInfo {
    ClockSource source;
    int sample_rate;
    int64_t frame_position;
    int64_t timestamp_ns;
    bool is_locked;
};

class AudioClockSync {
public:
    AudioClockSync();
    ~AudioClockSync();

    // Initialization
    bool Initialize(int sample_rate, ClockSource source = ClockSource::INTERNAL);
    bool IsInitialized() const { return initialized_; }

    // Clock operations
    void UpdateClock(int64_t frame_position);
    bool SyncToExternal(int64_t external_position, int64_t external_timestamp_ns);

    // Information
    const ClockInfo& GetClockInfo() const { return clock_info_; }
    int64_t GetCurrentFrame() const { return clock_info_.frame_position; }
    double GetCurrentTime() const;

    // Drift detection
    double GetDriftPercentage() const { return drift_percentage_; }
    bool CheckClockLock() const;

    // Measured rate ratio (actual/nominal) from timestamped frame
    // regression — 1.0 means no drift. This is what an adaptive
    // resampler needs as its control input.
    double GetMeasuredRateRatio() const { return measured_ratio_; }
    // Continuous correction ratio for the resampling stage, driven by
    // a PI controller over the position error in SyncToExternal —
    // replacing hard position snaps (which are audible discontinuities)
    // with the smooth micro-adjustment loop of the kokkinizita design.
    double GetCorrectionRatio() const { return correction_ratio_; }

    // Sample rate conversion
    bool CalculateSampleRateRatio(int source_rate, int target_rate, double& ratio);

private:
    ClockInfo clock_info_;
    bool initialized_;
    double drift_percentage_;
    std::vector<int64_t> frame_history_;
    // Timestamped pairs for regression drift estimation — frame
    // counts alone cannot measure rate (the update cadence is unknown);
    // only the slope of frame-position against wall time can.
    std::vector<int64_t> timestamp_history_;
    double measured_ratio_ = 1.0;
    // PI controller state for continuous correction.
    double correction_ratio_ = 1.0;
    double pi_integral_ = 0.0;
    
    void UpdateDrift();
};

}  // namespace XER::Audio::Core
