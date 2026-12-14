#include "spectrum_analyzer.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPi = 3.14159265358979323846f;
// Number of display bins across the log axis — resolution independent
// of the FFT size so different fft sizes render the same shape.
constexpr size_t kDisplayBins = 96;
// Smoothing time constants: fast attack so transients register,
// slower release so the shape is readable.
constexpr float kAttackTau = 0.02f;
constexpr float kReleaseTau = 0.15f;
// Peak hold: linear decay in dB per second after the hold time.
constexpr float kPeakHoldSeconds = 0.7f;
constexpr float kPeakDecayDbPerSec = 12.0f;
} // namespace

SpectrumAnalyzer::SpectrumAnalyzer() = default;

std::shared_ptr<SpectrumAnalyzer> SpectrumAnalyzer::Create() {
    return std::shared_ptr<SpectrumAnalyzer>(new SpectrumAnalyzer());
}

bool SpectrumAnalyzer::Initialize(float sample_rate, size_t fft_size) {
    if (sample_rate <= 0.0f || fft_size < 256 || (fft_size & (fft_size - 1)) != 0) {
        return false;
    }
    sample_rate_ = sample_rate;
    fft_size_ = fft_size;
    fft_ = std::make_unique<Audio::DSP::FFTEngine>(fft_size);
    window_.assign(fft_size, 0.0f);
    for (size_t i = 0; i < fft_size; ++i) {
        window_[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * i / (fft_size - 1));
    }
    frame_.assign(fft_size, 0.0f);
    feed_buffer_.assign(fft_size, 0.0f);
    feed_fill_ = 0;
    smooth_db_.assign(kDisplayBins, floor_db_);
    peak_db_.assign(kDisplayBins, floor_db_);
    peak_hold_.assign(kDisplayBins, 0.0f);
    initialized_ = true;
    return true;
}

void SpectrumAnalyzer::SetFloorDb(float db) { floor_db_ = std::min(db, -20.0f); }
void SpectrumAnalyzer::SetCeilingDb(float db) { ceiling_db_ = std::max(db, -10.0f); }
void SpectrumAnalyzer::SetShowPeaks(bool show) { show_peaks_ = show; }

void SpectrumAnalyzer::FeedSamples(const float* input, size_t count) {
    if (!initialized_ || input == nullptr) {
        return;
    }
    // Ring-fill the frame buffer; transform whenever a full frame
    // accumulates, 50% overlap by re-transforming the trailing half.
    size_t pos = 0;
    while (pos < count) {
        const size_t take = std::min(count - pos, fft_size_ - feed_fill_);
        std::copy(input + pos, input + pos + take, feed_buffer_.begin() + feed_fill_);
        feed_fill_ += take;
        pos += take;
        if (feed_fill_ == fft_size_) {
            TransformFrame();
            // Slide half a frame for the next transform (50% overlap).
            std::copy(feed_buffer_.begin() + fft_size_ / 2, feed_buffer_.end(),
                      feed_buffer_.begin());
            feed_fill_ = fft_size_ / 2;
        }
    }
}

void SpectrumAnalyzer::TransformFrame() {
    for (size_t i = 0; i < fft_size_; ++i) {
        frame_[i] = feed_buffer_[i] * window_[i];
    }
    fft_->Forward(frame_.data(), fft_size_);
    const auto& mag_spec = fft_->GetSpectrum();

    // Map FFT bins onto the log-frequency display bins: each display
    // bin takes the MAX of the linear bins falling inside its log
    // span — max, not average, so narrow peaks never wash out as the
    // spans widen toward high frequencies.
    const float fmin = 20.0f;
    const float fmax = sample_rate_ * 0.5f;
    const float bin_hz = sample_rate_ / static_cast<float>(fft_size_);
    for (size_t d = 0; d < kDisplayBins; ++d) {
        const float f0 = fmin * std::pow(fmax / fmin, static_cast<float>(d) / kDisplayBins);
        const float f1 = fmin * std::pow(fmax / fmin, static_cast<float>(d + 1) / kDisplayBins);
        const size_t k0 = std::max<size_t>(1, static_cast<size_t>(f0 / bin_hz));
        const size_t k1 = std::min(fft_size_ / 2, std::max(k0 + 1, static_cast<size_t>(f1 / bin_hz)));
        float peak = 0.0f;
        for (size_t k = k0; k < k1; ++k) {
            peak = std::max(peak, std::abs(mag_spec[k]));
        }
        // Window coherence correction (Hann loses ~half amplitude on a
        // centered tone) + FFT length normalization.
        const float db = 20.0f * std::log10(peak * 4.0f / static_cast<float>(fft_size_) + 1e-9f);
        // Attack fast, release slow — per display bin.
        const float tau = db > smooth_db_[d] ? kAttackTau : kReleaseTau;
        // Frames arrive at roughly the feed cadence; approximate the
        // step as the hop duration.
        const float dt = static_cast<float>(fft_size_ / 2) / sample_rate_;
        smooth_db_[d] += (db - smooth_db_[d]) * (1.0f - std::exp(-dt / tau));
        // True peak hold: a new peak re-arms the hold timer, the level
        // pins for the hold time, THEN decays linearly. Decaying from
        // the instant of the peak (the constant was previously unused)
        // means nothing ever visibly holds.
        if (db >= peak_db_[d]) {
            peak_db_[d] = db;
            peak_hold_[d] = kPeakHoldSeconds;
        } else if (peak_hold_[d] > 0.0f) {
            peak_hold_[d] -= dt;
        } else {
            peak_db_[d] = std::max(db, peak_db_[d] - kPeakDecayDbPerSec * dt);
        }
    }
}

float SpectrumAnalyzer::XForFreq(float hz, const Layout::Rect& inner) const {
    const float fmin = 20.0f;
    const float fmax = sample_rate_ * 0.5f;
    const float t = std::log(hz / fmin) / std::log(fmax / fmin);
    return inner.x + t * inner.width;
}

void SpectrumAnalyzer::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size SpectrumAnalyzer::GetMinSize() const { return {140.0f, 60.0f}; }
Layout::Size SpectrumAnalyzer::GetPreferredSize() const { return {320.0f, 140.0f}; }
Layout::Size SpectrumAnalyzer::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void SpectrumAnalyzer::Tick(double) {
    // The transform cadence is feed-driven; the display just repaints.
    if (initialized_) {
        Invalidate();
    }
}

bool SpectrumAnalyzer::HandleEvent(const Event&) {
    return false;  // display-only
}

void SpectrumAnalyzer::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    if (bounds_.width < 40.0f || bounds_.height < 30.0f) {
        return;
    }
    const float pad = 6.0f;
    const Layout::Rect inner{bounds_.x + pad, bounds_.y + pad,
                             bounds_.width - 2.0f * pad,
                             bounds_.height - 2.0f * pad};
    const bool enabled = IsEnabled();
    const Theme::Color accent = enabled ? tokens.accent : tokens.muted;

    renderer.FillRect(inner, tokens.background, 4.0f);
    renderer.StrokeRect(inner, tokens.border, 1.0f, 4.0f);

    // Octave grid: 100, 1k, 10k vertical lines with labels; -20/-40/-60
    // horizontal guides.
    Theme::Color grid = tokens.muted;
    grid.a *= 0.3f;
    const float grid_freqs[] = {100.0f, 1000.0f, 10000.0f};
    const char* grid_labels[] = {"100", "1k", "10k"};
    Rendering::TextStyle label_style;
    label_style.size = 9.0f;
    label_style.color = tokens.muted;
    for (int i = 0; i < 3; ++i) {
        if (grid_freqs[i] >= sample_rate_ * 0.5f) {
            continue;
        }
        const float gx = XForFreq(grid_freqs[i], inner);
        renderer.DrawLine({gx, inner.y}, {gx, inner.y + inner.height}, grid, 0.5f);
        renderer.DrawText(grid_labels[i], {gx + 2.0f, inner.y + inner.height - 13.0f,
                                           24.0f, 11.0f}, label_style);
    }
    for (float db = -20.0f; db >= floor_db_ + 1.0f; db -= 20.0f) {
        const float t = (db - floor_db_) / (ceiling_db_ - floor_db_);
        const float gy = inner.y + inner.height * (1.0f - t);
        renderer.DrawLine({inner.x, gy}, {inner.x + inner.width, gy}, grid, 0.5f);
    }

    // The magnitude curve.
    auto y_for_db = [&](float db) {
        const float t = std::clamp((db - floor_db_) / (ceiling_db_ - floor_db_), 0.0f, 1.0f);
        return inner.y + inner.height * (1.0f - t);
    };
    Layout::Point prev{};
    for (size_t d = 0; d < kDisplayBins; ++d) {
        const float x = inner.x + inner.width * (static_cast<float>(d) + 0.5f) / kDisplayBins;
        const float y = y_for_db(smooth_db_[d]);
        const Layout::Point cur{x, y};
        if (d > 0) {
            renderer.DrawLine(prev, cur, accent, 1.6f);
        }
        prev = cur;
    }

    // Peak-hold markers: short horizontal caps at the held level.
    if (show_peaks_) {
        Theme::Color peak_color = tokens.foreground;
        peak_color.a *= 0.75f;
        for (size_t d = 0; d < kDisplayBins; ++d) {
            if (peak_db_[d] <= smooth_db_[d] + 1.0f) {
                continue;
            }
            const float x = inner.x + inner.width * (static_cast<float>(d) + 0.5f) / kDisplayBins;
            const float y = y_for_db(peak_db_[d]);
            const float half_w = inner.width / kDisplayBins * 0.4f;
            renderer.DrawLine({x - half_w, y}, {x + half_w, y}, peak_color, 1.2f);
        }
    }
}

std::string SpectrumAnalyzer::GetDebugText() const {
    return "SpectrumAnalyzer bins=" + std::to_string(kDisplayBins);
}

} // namespace XER::UI::Widgets
