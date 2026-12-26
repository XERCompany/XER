// AudioWaveSurface — the waveform/spectrogram view of the Audio Editor
// workspace (see audio_workspace.h).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

#include "audio_workspace.h"
#include "rendering/renderer.h"
#include "ve_theme.h"

namespace XER::VideoEditor::Ui2 {

namespace W = XER::UI::Widgets;
namespace Layout = XER::UI::Layout;
namespace Rendering = XER::UI::Rendering;
using AudioEdit::Range;

namespace {

constexpr float kOverviewH = 30.0f;
constexpr float kRulerH = 20.0f;
constexpr float kEdgeGrab = 5.0f;
constexpr double kMinFramesPerPx = 1.0 / 32.0;

struct Bgr {
    float b, g, r;
};

Bgr ToBgr(const Theme::Color& c) {
    return {c.b * 255.0f, c.g * 255.0f, c.r * 255.0f};
}

class Raster {
public:
    Raster(std::vector<std::uint8_t>* px, int w, int h, Bgr fill)
        : px_(px), w_(w), h_(h) {
        px_->resize(static_cast<std::size_t>(w) * h * 4);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) Set(x, y, fill);
        }
    }
    void Set(int x, int y, Bgr c) {
        std::uint8_t* p =
            px_->data() + (static_cast<std::size_t>(y) * w_ + x) * 4;
        p[0] = static_cast<std::uint8_t>(c.b);
        p[1] = static_cast<std::uint8_t>(c.g);
        p[2] = static_cast<std::uint8_t>(c.r);
        p[3] = 255;
    }
    void Column(int x, float y0, float y1, Bgr c) {
        const int a = std::clamp(static_cast<int>(std::floor(y0)), 0,
                                 h_ - 1);
        const int b = std::clamp(static_cast<int>(std::ceil(y1)), a + 1,
                                 h_);
        for (int y = a; y < b; ++y) Set(x, y, c);
    }
    void HLine(int y, Bgr c) {
        if (y < 0 || y >= h_) return;
        for (int x = 0; x < w_; ++x) Set(x, y, c);
    }

private:
    std::vector<std::uint8_t>* px_;
    int w_, h_;
};

// Perceptual dark-to-bright ramp for the spectrogram.
Bgr Heat(float t) {
    static constexpr std::array<Bgr, 6> kStops = {
        Bgr{14, 8, 8},     Bgr{96, 22, 40},   Bgr{140, 40, 130},
        Bgr{90, 70, 220},  Bgr{40, 165, 250}, Bgr{190, 245, 252}};
    t = std::clamp(t, 0.0f, 1.0f) * (kStops.size() - 1);
    const std::size_t i =
        std::min(static_cast<std::size_t>(t), kStops.size() - 2);
    const float f = t - static_cast<float>(i);
    const Bgr &a = kStops[i], &b = kStops[i + 1];
    return {a.b + (b.b - a.b) * f, a.g + (b.g - a.g) * f,
            a.r + (b.r - a.r) * f};
}

std::string FormatTime(double seconds, bool millis) {
    char buf[48];
    const int minutes = static_cast<int>(seconds / 60.0);
    const double rest = seconds - minutes * 60.0;
    std::snprintf(buf, sizeof(buf), millis ? "%d:%06.3f" : "%d:%02.0f",
                  minutes, rest);
    return buf;
}

double NowSeconds() {
    return std::chrono::duration<double>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace

AudioWaveSurface::AudioWaveSurface(Hooks hooks) : hooks_(std::move(hooks)) {
    SetFocusable(true);
}

std::shared_ptr<AudioWaveSurface> AudioWaveSurface::Create(Hooks hooks) {
    return std::shared_ptr<AudioWaveSurface>(
        new AudioWaveSurface(std::move(hooks)));
}

void AudioWaveSurface::SetDocument(const AudioEdit::AudioDocument* doc) {
    doc_ = doc;
    cursor_ = 0;
    selection_ = {};
    playhead_ = -1;
    amplitude_ = 1.0f;
    fit_pending_ = true;
    DocumentEdited();
}

void AudioWaveSurface::DocumentEdited() {
    if (doc_ != nullptr) peaks_.Build(doc_->Data());
    lanes_dirty_ = overview_dirty_ = true;
    SetCursor(cursor_);
    SetSelection(selection_);
    ClampView();
    Invalidate();
}

void AudioWaveSurface::SetView(View view) {
    view_ = view;
    lanes_dirty_ = true;
    Invalidate();
}

void AudioWaveSurface::SetPlayhead(std::int64_t frame) {
    if (playhead_ == frame) return;
    playhead_ = frame;
    Invalidate();
}

void AudioWaveSurface::SetCursor(std::int64_t frame) {
    cursor_ = std::clamp<std::int64_t>(
        frame, 0, doc_ != nullptr ? doc_->Frames() : 0);
    Invalidate();
}

void AudioWaveSurface::SetSelection(Range range) {
    const std::int64_t n = doc_ != nullptr ? doc_->Frames() : 0;
    range.begin = std::clamp<std::int64_t>(range.begin, 0, n);
    range.end = std::clamp<std::int64_t>(range.end, 0, n);
    if (range.Empty()) range = {};
    selection_ = range;
    if (!range.Empty()) cursor_ = range.begin;
    Invalidate();
}

// ---- view ----

Layout::Rect AudioWaveSurface::OverviewRect() const {
    const Layout::Rect b = GetBounds();
    return {b.x, b.y, b.width, kOverviewH};
}

Layout::Rect AudioWaveSurface::RulerRect() const {
    const Layout::Rect b = GetBounds();
    return {b.x, b.y + kOverviewH, b.width, kRulerH};
}

Layout::Rect AudioWaveSurface::LanesRect() const {
    const Layout::Rect b = GetBounds();
    const float top = kOverviewH + kRulerH;
    return {b.x, b.y + top, b.width, std::max(0.0f, b.height - top)};
}

double AudioWaveSurface::FrameAt(float x) const {
    return first_frame_ + (x - GetBounds().x) * frames_per_px_;
}

float AudioWaveSurface::XAt(double frame) const {
    return GetBounds().x +
           static_cast<float>((frame - first_frame_) / frames_per_px_);
}

void AudioWaveSurface::ClampView() {
    const double n = doc_ != nullptr ? static_cast<double>(doc_->Frames())
                                     : 0.0;
    const double width = std::max(1.0f, GetBounds().width);
    const double fit = std::max(n / width, kMinFramesPerPx);
    frames_per_px_ = std::clamp(frames_per_px_, kMinFramesPerPx, fit);
    first_frame_ = std::clamp(first_frame_, 0.0,
                              std::max(0.0, n - width * frames_per_px_));
    lanes_dirty_ = true;
}

void AudioWaveSurface::ZoomFit() {
    first_frame_ = 0.0;
    frames_per_px_ = 1e12;
    ClampView();
    Invalidate();
}

void AudioWaveSurface::ZoomTo(Range range) {
    if (range.Empty()) return;
    const double width = std::max(1.0f, GetBounds().width);
    frames_per_px_ = static_cast<double>(range.Length()) / (width * 0.9);
    first_frame_ = static_cast<double>(range.begin) -
                   width * 0.05 * frames_per_px_;
    ClampView();
    Invalidate();
}

void AudioWaveSurface::ZoomBy(float factor) {
    const double anchor = static_cast<double>(cursor_);
    const float x = std::clamp(XAt(anchor), GetBounds().x,
                               GetBounds().Right());
    const double at = FrameAt(x);
    frames_per_px_ /= factor;
    ClampView();
    first_frame_ = at - (x - GetBounds().x) * frames_per_px_;
    ClampView();
    Invalidate();
}

void AudioWaveSurface::ZoomVertical(float factor) {
    amplitude_ = std::clamp(amplitude_ * factor, 1.0f, 64.0f);
    lanes_dirty_ = true;
    Invalidate();
}

void AudioWaveSurface::EnsureVisible(std::int64_t frame) {
    const double span = GetBounds().width * frames_per_px_;
    const double f = static_cast<double>(frame);
    if (f >= first_frame_ && f <= first_frame_ + span) return;
    first_frame_ = f - span * 0.1;
    ClampView();
    Invalidate();
}

// ---- rasters ----

void AudioWaveSurface::RebuildLanes(const XER::UI::Theme::Tokens& tokens) {
    const Layout::Rect r = LanesRect();
    const int w = static_cast<int>(r.width);
    const int h = static_cast<int>(r.height);
    lanes_dirty_ = false;
    lanes_w_ = lanes_h_ = 0;
    if (w < 8 || h < 16 || doc_ == nullptr || doc_->Frames() == 0) return;
    lanes_w_ = w;
    lanes_h_ = h;
    Raster img(&lanes_bgra_, w, h, ToBgr(tokens.background));
    const AudioEdit::Pcm& pcm = doc_->Data();
    const int channels = pcm.Channels();
    const int wave_h = view_ == View::Waveform      ? h
                       : view_ == View::Spectrogram ? 0
                                                    : h / 2;

    const Bgr wave = ToBgr(tokens.waveform);
    const Bgr clip = ToBgr(tokens.danger);
    const Bgr grid = ToBgr(Theme::Mix(tokens.background, tokens.border,
                                      0.6f));
    const Bgr edge = ToBgr(tokens.border);
    for (int c = 0; c < channels && wave_h > 0; ++c) {
        const float top = static_cast<float>(wave_h) * c / channels;
        const float lane = static_cast<float>(wave_h) / channels;
        const float mid = top + lane * 0.5f;
        const float half = lane * 0.5f - 3.0f;
        for (const float v : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
            const float y = mid - v * half * amplitude_;
            if (y > top && y < top + lane) {
                img.HLine(static_cast<int>(y), grid);
            }
        }
        if (c > 0) img.HLine(static_cast<int>(top), edge);
        const auto y_of = [&](float v) {
            return std::clamp(mid - v * half * amplitude_, top + 1.0f,
                              top + lane - 1.0f);
        };
        float last_y = mid;
        for (int x = 0; x < w; ++x) {
            const double f0 = first_frame_ + x * frames_per_px_;
            if (f0 >= static_cast<double>(pcm.Frames())) break;
            float lo = 0.0f, hi = 0.0f;
            if (frames_per_px_ >= 1.0) {
                peaks_.Query(pcm, c, f0, f0 + frames_per_px_, &lo, &hi);
                img.Column(x, y_of(hi), y_of(lo) + 1.0f,
                           hi >= 0.9999f || lo <= -0.9999f ? clip : wave);
                continue;
            }
            // Closer than one sample per pixel: a connected line.
            const auto& data = pcm.ch[static_cast<std::size_t>(c)];
            const std::size_t i = static_cast<std::size_t>(f0);
            const float a = data[i];
            const float b = data[std::min(i + 1, data.size() - 1)];
            const float y = y_of(
                a + (b - a) * static_cast<float>(f0 - std::floor(f0)));
            if (x == 0) last_y = y;
            img.Column(x, std::min(y, last_y), std::max(y, last_y) + 1.0f,
                       wave);
            last_y = y;
        }
    }

    const int spec_h = h - wave_h;
    if (spec_h < 16) return;
    constexpr int kFft = 2048;
    const AudioEdit::Spectrogram spec = AudioEdit::ComputeSpectrogram(
        pcm,
        {static_cast<std::int64_t>(first_frame_),
         static_cast<std::int64_t>(first_frame_ + w * frames_per_px_) + 1},
        w, kFft);
    const double nyquist = pcm.sample_rate / 2.0;
    const double ratio = nyquist / 40.0;
    std::vector<float> bin_at(static_cast<std::size_t>(spec_h));
    for (int y = 0; y < spec_h; ++y) {
        const double hz =
            40.0 * std::pow(ratio, 1.0 - (y + 0.5) / spec_h);
        bin_at[static_cast<std::size_t>(y)] =
            static_cast<float>(hz / nyquist * (spec.bins - 1));
    }
    for (int x = 0; x < w; ++x) {
        const float* col =
            spec.db.data() + static_cast<std::size_t>(x) * spec.bins;
        for (int y = 0; y < spec_h; ++y) {
            const float at = bin_at[static_cast<std::size_t>(y)];
            const int i = std::min(static_cast<int>(at), spec.bins - 2);
            const float f = at - static_cast<float>(i);
            const float db = col[i] + (col[i + 1] - col[i]) * f;
            img.Set(x, wave_h + y, Heat((db + 105.0f) / 90.0f));
        }
    }
    if (wave_h > 0) img.HLine(wave_h, edge);
}

void AudioWaveSurface::RebuildOverview(
    const XER::UI::Theme::Tokens& tokens) {
    const int w = static_cast<int>(GetBounds().width);
    const int h = static_cast<int>(kOverviewH);
    overview_dirty_ = false;
    overview_w_ = 0;
    if (w < 8 || doc_ == nullptr || doc_->Frames() == 0) return;
    overview_w_ = w;
    Raster img(&overview_bgra_, w, h, ToBgr(tokens.panel));
    const AudioEdit::Pcm& pcm = doc_->Data();
    const Bgr wave = ToBgr(Theme::Mix(tokens.panel, tokens.waveform, 0.7f));
    const double step = static_cast<double>(pcm.Frames()) / w;
    for (int x = 0; x < w; ++x) {
        float lo = 0.0f, hi = 0.0f;
        for (int c = 0; c < pcm.Channels(); ++c) {
            float l = 0.0f, u = 0.0f;
            peaks_.Query(pcm, c, x * step, (x + 1) * step, &l, &u);
            lo = std::min(lo, l);
            hi = std::max(hi, u);
        }
        const float mid = h * 0.5f, half = h * 0.5f - 2.0f;
        img.Column(x, mid - std::min(1.0f, hi) * half,
                   mid - std::max(-1.0f, lo) * half + 1.0f, wave);
    }
}

// ---- widget ----

void AudioWaveSurface::Layout(const Layout::Rect& bounds) {
    const Layout::Rect old = GetBounds();
    SetBounds(bounds);
    if (old.width == bounds.width && old.height == bounds.height &&
        !fit_pending_) {
        return;
    }
    overview_dirty_ = true;
    if (fit_pending_ && bounds.width > 1.0f && doc_ != nullptr) {
        fit_pending_ = false;
        ZoomFit();
    }
    ClampView();
}

void AudioWaveSurface::Render(Rendering::Renderer& renderer,
                              const XER::UI::Theme::Tokens& tokens) {
    const Layout::Rect b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;
    renderer.PushClip(b);
    renderer.FillRect(b, tokens.background, 0.0f);
    const Rendering::TextStyle caption{tokens.muted, Theme::kFontCaption};
    if (doc_ == nullptr || doc_->Frames() == 0) {
        Rendering::TextStyle style{tokens.muted, Theme::kFontBody};
        const std::string text =
            "Open an audio or video file, record, or drop a file here";
        const float w = renderer.MeasureText(text, style).width;
        renderer.DrawText(text,
                          {b.x + (b.width - w) * 0.5f,
                           b.y + b.height * 0.45f, w + 4.0f, 20.0f},
                          style);
        renderer.PopClip();
        return;
    }
    if (overview_dirty_) RebuildOverview(tokens);
    if (lanes_dirty_) RebuildLanes(tokens);
    const Layout::Rect over = OverviewRect();
    const Layout::Rect ruler = RulerRect();
    const Layout::Rect lanes = LanesRect();
    const double rate = doc_->SampleRate();
    const double frames = static_cast<double>(doc_->Frames());

    // Overview with the visible window.
    if (overview_w_ > 0) {
        renderer.DrawFrameBgra(overview_bgra_.data(), overview_w_,
                               static_cast<int>(kOverviewH), over, 1.0f);
    }
    const float wx0 =
        b.x + static_cast<float>(first_frame_ / frames) * b.width;
    const float wx1 =
        b.x + static_cast<float>(std::min(
                  1.0, (first_frame_ + b.width * frames_per_px_) / frames)) *
                  b.width;
    renderer.FillRect({wx0, over.y, std::max(2.0f, wx1 - wx0), over.height},
                      Theme::WithAlpha(tokens.accent, 0.14f), 0.0f);
    renderer.StrokeRect(
        {wx0, over.y + 0.5f, std::max(2.0f, wx1 - wx0), over.height - 1.0f},
        Theme::WithAlpha(tokens.accent, 0.7f), 1.0f, 2.0f);

    if (lanes_w_ > 0) {
        renderer.DrawFrameBgra(lanes_bgra_.data(), lanes_w_, lanes_h_,
                               {lanes.x, lanes.y,
                                static_cast<float>(lanes_w_),
                                static_cast<float>(lanes_h_)},
                               1.0f);
    }

    // Ruler: 1-2-5 steps at least 84 px apart.
    renderer.FillRect(ruler, tokens.panel, 0.0f);
    const double min_step = 84.0 * frames_per_px_ / rate;
    double step = std::pow(10.0, std::floor(std::log10(min_step)));
    for (const double k : {1.0, 2.0, 5.0, 10.0}) {
        if (step * k >= min_step) {
            step *= k;
            break;
        }
    }
    for (double t = std::floor(first_frame_ / rate / step) * step;; t += step) {
        const float x = XAt(t * rate);
        if (x > b.Right()) break;
        if (x < b.x - 1.0f) continue;
        renderer.DrawLine({x, ruler.y + 12.0f}, {x, ruler.Bottom()},
                          tokens.border, 1.0f);
        renderer.DrawText(FormatTime(t, step < 1.0),
                          {x + 4.0f, ruler.y + 2.0f, 80.0f, 14.0f},
                          caption);
    }

    // Lane captions.
    if (view_ != View::Spectrogram) {
        const int n = doc_->Channels();
        const float wave_h =
            view_ == View::Both ? lanes.height * 0.5f : lanes.height;
        for (int c = 0; c < n && n <= 2; ++c) {
            renderer.DrawText(n == 1 ? "M" : c == 0 ? "L" : "R",
                              {lanes.x + 6.0f,
                               lanes.y + wave_h * c / n + 4.0f, 20.0f,
                               14.0f},
                              caption);
        }
    }
    if (view_ != View::Waveform) {
        const float top =
            view_ == View::Both ? lanes.y + lanes.height * 0.5f : lanes.y;
        const float h = lanes.Bottom() - top;
        const double ratio = rate / 2.0 / 40.0;
        for (const auto& [hz, label] :
             {std::pair{100.0, "100"}, {1000.0, "1k"}, {5000.0, "5k"},
              {10000.0, "10k"}, {20000.0, "20k"}}) {
            if (hz >= rate / 2.0) continue;
            const float y =
                top + h * static_cast<float>(
                              1.0 - std::log(hz / 40.0) / std::log(ratio));
            renderer.DrawText(label, {lanes.x + 6.0f, y - 7.0f, 40.0f,
                                      14.0f},
                              {tokens.foreground, Theme::kFontCaption});
        }
    }

    // Selection, markers, cursor, playhead.
    if (!selection_.Empty()) {
        const float x0 = std::max(
            b.x, XAt(static_cast<double>(selection_.begin)));
        const float x1 = std::min(
            b.Right(), XAt(static_cast<double>(selection_.end)));
        if (x1 > x0) {
            renderer.FillRect({x0, ruler.y, x1 - x0, b.Bottom() - ruler.y},
                              Theme::WithAlpha(tokens.accent, 0.22f), 0.0f);
            for (const float x : {x0, x1}) {
                renderer.DrawLine({x, ruler.y}, {x, b.Bottom()},
                                  Theme::WithAlpha(tokens.accent, 0.8f),
                                  1.0f);
            }
        }
    }
    for (const AudioEdit::AudioMarker& m : doc_->Markers()) {
        const float x = XAt(static_cast<double>(m.frame));
        if (x < b.x || x > b.Right()) continue;
        renderer.DrawLine({x, ruler.y}, {x, b.Bottom()},
                          tokens.warning_chip, 1.0f);
        renderer.FillRect({x, ruler.y, 6.0f, 8.0f}, tokens.warning_chip,
                          1.0f);
        renderer.DrawText(m.name, {x + 9.0f, lanes.y + 2.0f, 160.0f, 14.0f},
                          {tokens.warning_chip, Theme::kFontCaption});
    }
    const float cx = XAt(static_cast<double>(cursor_));
    if (selection_.Empty() && cx >= b.x && cx <= b.Right()) {
        renderer.DrawLine({cx, ruler.y}, {cx, b.Bottom()},
                          tokens.foreground, 1.0f);
    }
    if (playhead_ >= 0) {
        const float px = XAt(static_cast<double>(playhead_));
        if (px >= b.x && px <= b.Right()) {
            renderer.DrawLine({px, ruler.y}, {px, b.Bottom()},
                              tokens.playhead, 2.0f);
        }
    }
    renderer.PopClip();
}

bool AudioWaveSurface::HandleEvent(const W::Event& event) {
    using Type = W::Event::Type;
    const Layout::Point p = event.position;
    const bool inside = GetBounds().Contains(p);
    const bool loaded = doc_ != nullptr && doc_->Frames() > 0;
    const auto frame_at = [&](float x) {
        return std::clamp<std::int64_t>(std::llround(FrameAt(x)), 0,
                                        doc_->Frames());
    };
    const auto overview_to = [&](float x) {
        const Layout::Rect b = GetBounds();
        const double span = b.width * frames_per_px_;
        first_frame_ = (x - b.x) / b.width *
                           static_cast<double>(doc_->Frames()) -
                       span * 0.5;
        ClampView();
        Invalidate();
    };
    const auto changed = [&] {
        if (hooks_.on_changed) hooks_.on_changed();
    };
    switch (event.type) {
        case Type::MouseWheel: {
            if (!inside || !loaded) return false;
            const float notches = event.wheel_delta / 120.0f;
            if (event.is_ctrl || event.is_alt) {
                ZoomVertical(std::pow(1.25f, notches));
            } else if (event.is_shift) {
                first_frame_ -= notches * 80.0 * frames_per_px_;
                ClampView();
            } else {
                const double at = FrameAt(p.x);
                frames_per_px_ /= std::pow(1.25, notches);
                ClampView();
                first_frame_ = at - (p.x - GetBounds().x) * frames_per_px_;
                ClampView();
            }
            Invalidate();
            return true;
        }
        case Type::MouseDown: {
            if (!inside) return false;
            if (event.mouse_button == W::MouseButton::Right) {
                if (hooks_.on_context_menu) hooks_.on_context_menu(p);
                return true;
            }
            if (!loaded) return true;
            drag_x_ = p.x;
            if (event.mouse_button == W::MouseButton::Middle) {
                drag_ = Drag::Pan;
                return true;
            }
            if (OverviewRect().Contains(p)) {
                drag_ = Drag::Overview;
                overview_to(p.x);
                return true;
            }
            const double now = NowSeconds();
            if (now - last_click_ < 0.35) {
                // Double click: the span between the nearest markers.
                Range span{0, doc_->Frames()};
                const std::int64_t at = frame_at(p.x);
                for (const auto& m : doc_->Markers()) {
                    if (m.frame <= at) span.begin = m.frame;
                    if (m.frame > at) {
                        span.end = m.frame;
                        break;
                    }
                }
                SetSelection(span);
                last_click_ = -1.0;
                changed();
                return true;
            }
            last_click_ = now;
            drag_ = Drag::Select;
            const float x0 = XAt(static_cast<double>(selection_.begin));
            const float x1 = XAt(static_cast<double>(selection_.end));
            if (!selection_.Empty() && std::abs(p.x - x0) <= kEdgeGrab) {
                anchor_ = selection_.end;
            } else if (!selection_.Empty() &&
                       std::abs(p.x - x1) <= kEdgeGrab) {
                anchor_ = selection_.begin;
            } else if (event.is_shift) {
                anchor_ = selection_.Empty() ? cursor_ : selection_.begin;
                const std::int64_t at = frame_at(p.x);
                SetSelection({std::min(anchor_, at), std::max(anchor_, at)});
                changed();
            } else {
                anchor_ = frame_at(p.x);
                SetSelection({});
                SetCursor(anchor_);
                changed();
            }
            return true;
        }
        case Type::MouseMove: {
            if (drag_ == Drag::None || !loaded) return inside;
            if (drag_ == Drag::Pan) {
                first_frame_ -= (p.x - drag_x_) * frames_per_px_;
                drag_x_ = p.x;
                ClampView();
                Invalidate();
            } else if (drag_ == Drag::Overview) {
                overview_to(p.x);
            } else if (std::abs(p.x - drag_x_) >= 2.0f) {
                const std::int64_t at = frame_at(p.x);
                SetSelection({std::min(anchor_, at), std::max(anchor_, at)});
                changed();
            }
            return true;
        }
        case Type::MouseUp: {
            const Drag was = std::exchange(drag_, Drag::None);
            if (was == Drag::Select && selection_.Empty() &&
                hooks_.on_seek) {
                hooks_.on_seek(cursor_);
            }
            return was != Drag::None;
        }
        default:
            return hooks_.on_event ? hooks_.on_event(event) : false;
    }
}

}  // namespace XER::VideoEditor::Ui2
