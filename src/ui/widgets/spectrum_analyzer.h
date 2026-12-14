#ifndef XER_UI_WIDGETS_SPECTRUM_ANALYZER_H
#define XER_UI_WIDGETS_SPECTRUM_ANALYZER_H

#include <memory>
#include <string>
#include <vector>

#include "../audio/dsp_algorithms/dsp_fft_engine.h"
#include "motion/motion.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Spectrum analyzer — live frequency-domain level display (audio-ui
// Spectrum Analyzer model): log-frequency axis in hertz, magnitude in
// dB, with held peaks that decay slowly — the standard analyzer of
// every EQ and metering suite.
//
// Feed mono samples per block; the widget FFTs internally on the
// project FFTEngine at its own cadence. Peak-hold per bin with slow
// linear decay is the metering convention (peaks readable at a
// glance without freezing the display).
//
// Rendering choices follow analyzer practice: log-frequency mapping
// with octave grid lines (100/1k/10k), magnitude smoothing across
// neighboring bins for stable reading, noise floor at -90 dB.
class SpectrumAnalyzer final : public Widget {
public:
    static std::shared_ptr<SpectrumAnalyzer> Create();

    bool Initialize(float sample_rate, size_t fft_size = 2048);

    // Feed input samples — any count per call; the analyzer buffers
    // internally and transforms when a full frame accumulates.
    void FeedSamples(const float* input, size_t count);

    void SetFloorDb(float db);       // display bottom, default -90
    void SetCeilingDb(float db);     // display top, default 0
    void SetShowPeaks(bool show);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    SpectrumAnalyzer();

    float sample_rate_ = 48000.0f;
    size_t fft_size_ = 2048;
    bool initialized_ = false;

    std::unique_ptr<Audio::DSP::FFTEngine> fft_;
    std::vector<float> window_;
    std::vector<float> frame_;
    std::vector<float> feed_buffer_;
    size_t feed_fill_ = 0;

    // Smoothed magnitude per display bin + peak hold state, dB.
    std::vector<float> smooth_db_;
    std::vector<float> peak_db_;
    std::vector<float> peak_hold_;  // per-bin seconds remaining before decay
    float floor_db_ = -90.0f;
    float ceiling_db_ = 0.0f;
    bool show_peaks_ = true;

    Layout::Rect bounds_{};

    void TransformFrame();
    float XForFreq(float hz, const Layout::Rect& inner) const;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SPECTRUM_ANALYZER_H
