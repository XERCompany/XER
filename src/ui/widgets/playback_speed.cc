#include "widgets/playback_speed.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPillHeight = 26.0f;
constexpr float kPillWidth = 56.0f;
constexpr float kRowHeight = 26.0f;

std::string FormatRate(float rate) {
    char buf[16];
    if (std::fabs(rate - std::round(rate)) < 0.001f) {
        std::snprintf(buf, sizeof(buf), "%d×",
                      static_cast<int>(std::round(rate)));
    } else {
        std::snprintf(buf, sizeof(buf), "%g×", static_cast<double>(rate));
    }
    return buf;
}
} // namespace

PlaybackSpeed::PlaybackSpeed() {
    SetFocusable(true);
}

std::shared_ptr<PlaybackSpeed> PlaybackSpeed::Create() {
    return std::shared_ptr<PlaybackSpeed>(new PlaybackSpeed());
}

void PlaybackSpeed::SetRate(float rate) {
    rate_ = rate;
    Invalidate();
}

void PlaybackSpeed::SetLadder(std::vector<float> rates) {
    ladder_ = std::move(rates);
    Invalidate();
}

void PlaybackSpeed::SetOnRateChange(std::function<void(float)> cb) {
    on_change_ = std::move(cb);
}

void PlaybackSpeed::Layout(const Layout::Rect& bounds) {
    if (open_) {
        // Grow bounds over the dropdown so hits route here.
        const float drop_h =
            kRowHeight * static_cast<float>(ladder_.size()) + 8.0f;
        SetBounds(bounds.Union(
            Layout::Rect{bounds.x, bounds.y + bounds.height + 4.0f,
                         bounds.width, drop_h}));
    } else {
        SetBounds(bounds);
    }
}

bool PlaybackSpeed::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    const auto b = GetBounds();
    const Layout::Rect pill{b.x, b.y, kPillWidth, kPillHeight};

    if (event.type == Event::Type::Click) {
        const auto& p = event.position;
        if (open_) {
            const Layout::Rect drop{pill.x, pill.y + pill.height + 4.0f,
                                    pill.width,
                                    kRowHeight * static_cast<float>(ladder_.size()) + 8.0f};
            if (drop.Contains(p)) {
                const int row = static_cast<int>(
                    (p.y - drop.y - 4.0f) / kRowHeight);
                if (row >= 0 && row < static_cast<int>(ladder_.size())) {
                    rate_ = ladder_[row];
                    if (on_change_) on_change_(rate_);
                }
            }
            open_ = false;
            RequestLayout();
            Invalidate();
            return true;
        }
        if (pill.Contains(p)) {
            // Tap cycles the three most common rates: the podcast
            // gesture. The ladder opens on the chevron zone.
            if (p.x > pill.Right() - 16.0f) {
                open_ = true;
                RequestLayout();
                Invalidate();
                return true;
            }
            static const float kCycle[] = {1.0f, 1.25f, 1.5f, 2.0f, 0.5f};
            int best = 0;
            float best_d = 1e9f;
            for (int i = 0; i < 5; ++i) {
                const float d = std::fabs(kCycle[i] - rate_);
                if (d < best_d) {
                    best_d = d;
                    best = i;
                }
            }
            rate_ = kCycle[(best + 1) % 5];
            if (on_change_) on_change_(rate_);
            Invalidate();
            return true;
        }
        return false;
    }
    if (event.type == Event::Type::KeyDown && open_) {
        if (event.key == KeyCode::Escape) {
            open_ = false;
            RequestLayout();
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::ArrowDown ||
            event.key == KeyCode::ArrowUp) {
            const int n = static_cast<int>(ladder_.size());
            const int delta = event.key == KeyCode::ArrowDown ? 1 : -1;
            highlight_ = (highlight_ + delta + n) % n;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Enter && highlight_ >= 0 &&
            highlight_ < static_cast<int>(ladder_.size())) {
            rate_ = ladder_[highlight_];
            if (on_change_) on_change_(rate_);
            open_ = false;
            RequestLayout();
            Invalidate();
            return true;
        }
    }
    if (event.type == Event::Type::MouseMove && open_) {
        const auto& p = event.position;
        const Layout::Rect drop{pill.x, pill.y + pill.height + 4.0f,
                                pill.width,
                                kRowHeight * static_cast<float>(ladder_.size()) + 8.0f};
        if (drop.Contains(p)) {
            const int row = static_cast<int>((p.y - drop.y - 4.0f) / kRowHeight);
            if (row != highlight_ && row >= 0 &&
                row < static_cast<int>(ladder_.size())) {
                highlight_ = row;
                Invalidate();
            }
            return true;
        }
    }
    return false;
}

void PlaybackSpeed::Render(Rendering::Renderer& renderer,
                           const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    const Layout::Rect pill{b.x, b.y, kPillWidth, kPillHeight};

    // The pill: recessed when off-speed, plain at 1x — the rate is
    // only noise when it differs from real time.
    const bool off_speed = std::fabs(rate_ - 1.0f) > 0.001f;
    renderer.FillRect(pill, off_speed ? tokens.secondary : tokens.surface,
                      kPillHeight * 0.5f);
    renderer.StrokeRect(pill,
                        off_speed ? tokens.accent : tokens.border,
                        off_speed ? 1.5f : 1.0f, kPillHeight * 0.5f);

    Rendering::TextStyle style;
    style.size = 12.0f;
    style.weight = off_speed ? 600 : 400;
    style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const std::string label = FormatRate(rate_);
    const float tw = renderer.MeasureText(label, style).width;
    const float th = renderer.MeasureText(label, style).height;
    renderer.DrawText(label,
                      {pill.x + (pill.width - tw - 10.0f) * 0.5f,
                       pill.y + (pill.height - th) * 0.5f, tw + 1.0f, th + 1.0f},
                      style);

    // Small chevron marking the ladder zone.
    const float cx = pill.Right() - 10.0f;
    const float cy = pill.y + pill.height * 0.5f;
    renderer.DrawLine({cx - 3.0f, cy - 1.5f}, {cx, cy + 1.5f},
                      tokens.muted, 1.4f);
    renderer.DrawLine({cx, cy + 1.5f}, {cx + 3.0f, cy - 1.5f},
                      tokens.muted, 1.4f);

    if (!open_) return;

    // Dropdown ladder.
    const Layout::Rect drop{pill.x, pill.y + pill.height + 4.0f,
                            pill.width,
                            kRowHeight * static_cast<float>(ladder_.size()) + 8.0f};
    renderer.FillRect(drop, tokens.surface, tokens.radius_medium);
    renderer.StrokeRect(drop, tokens.border, 1.0f, tokens.radius_medium);
    for (std::size_t i = 0; i < ladder_.size(); ++i) {
        const float iy = drop.y + 4.0f + kRowHeight * static_cast<float>(i);
        const bool hi = static_cast<int>(i) == highlight_;
        const bool current = std::fabs(ladder_[i] - rate_) < 0.001f;
        const Layout::Rect row{drop.x + 2.0f, iy, drop.width - 4.0f,
                               kRowHeight};
        if (hi) {
            renderer.FillRect(row, tokens.hover, tokens.radius_small);
        }
        Rendering::TextStyle rs;
        rs.size = 12.0f;
        rs.weight = current ? 700 : 400;
        rs.color = current ? tokens.accent : tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &rs);
        const std::string rl = FormatRate(ladder_[i]);
        const float rw = renderer.MeasureText(rl, rs).width;
        renderer.DrawText(rl,
                          {row.x + (row.width - rw) * 0.5f, iy + 4.0f,
                           rw + 1.0f, kRowHeight - 6.0f},
                          rs);
    }
}

Layout::Size PlaybackSpeed::GetMinSize() const {
    return {kPillWidth, kPillHeight};
}

Layout::Size PlaybackSpeed::GetPreferredSize() const {
    return {kPillWidth, kPillHeight};
}

Layout::Size PlaybackSpeed::GetMaxSize() const {
    return {kPillWidth, kPillHeight};
}

} // namespace XER::UI::Widgets
