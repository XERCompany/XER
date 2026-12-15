#include "widgets/log_viewer.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kLineHeight = 17.0f;
constexpr float kPadX = 10.0f;
constexpr float kPadY = 6.0f;
constexpr float kScrollTau = 0.12f;
} // namespace

LogViewer::LogViewer() {
    SetFocusable(true);
}

std::shared_ptr<LogViewer> LogViewer::Create() {
    return std::shared_ptr<LogViewer>(new LogViewer());
}

void LogViewer::AppendLine(Level level, std::string text) {
    lines_.push_back({level, std::move(text)});
    if (lines_.size() > max_lines_) {
        lines_.erase(lines_.begin(),
                     lines_.begin() + (lines_.size() - max_lines_));
        if (!follow_) {
            // Dropped lines shift the user's anchor — compensate so
            // the visible content doesn't jump.
            scroll_target_ = std::max(0.0f, scroll_target_ - 1.0f);
            scroll_ = std::max(0.0f, scroll_ - 1.0f);
        }
    }
    if (follow_) {
        scroll_target_ = 0.0f;
    } else {
        ++pending_new_;
    }
    Invalidate();
}

void LogViewer::AppendText(std::string text) {
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t end = text.find('\n', pos);
        std::string line = text.substr(
            pos, end == std::string::npos ? std::string::npos : end - pos);
        // Cheap level sniffing: streamers rarely emit structured
        // levels, so prefix-matching covers the common formats.
        Level level = Level::Info;
        if (line.find("error") != std::string::npos ||
            line.find("ERROR") != std::string::npos ||
            line.find("Error:") != std::string::npos) {
            level = Level::Error;
        } else if (line.find("warn") != std::string::npos ||
                   line.find("WARN") != std::string::npos) {
            level = Level::Warn;
        } else if (line.find("debug") != std::string::npos ||
                   line.find("DEBUG") != std::string::npos) {
            level = Level::Debug;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        AppendLine(level, std::move(line));
        if (end == std::string::npos) break;
        pos = end + 1;
    }
}

void LogViewer::Clear() {
    lines_.clear();
    scroll_ = scroll_target_ = 0.0f;
    pending_new_ = 0;
    Invalidate();
}

void LogViewer::SetMaxLines(std::size_t max_lines) {
    max_lines_ = max_lines;
    Invalidate();
}

void LogViewer::SetFollow(bool follow) {
    follow_ = follow;
    if (follow_) {
        scroll_target_ = 0.0f;
        pending_new_ = 0;
    }
    Invalidate();
}

void LogViewer::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void LogViewer::Tick(double dt_seconds) {
    if (std::fabs(scroll_ - scroll_target_) > 0.01f) {
        const float step = (scroll_target_ - scroll_) *
            (1.0f - std::exp(static_cast<float>(-dt_seconds) / kScrollTau));
        scroll_ += step;
        if (std::fabs(scroll_target_ - scroll_) < 0.01f) {
            scroll_ = scroll_target_;
        }
        Invalidate();
    }
}

bool LogViewer::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    const auto b = GetBounds();
    const float visible =
        std::max(1.0f, (b.height - 2.0f * kPadY) / kLineHeight);
    const float max_scroll =
        std::max(0.0f, static_cast<float>(lines_.size()) - visible);

    if (event.type == Event::Type::MouseWheel) {
        if (!b.Contains(event.position)) return false;
        const float notches = event.wheel_delta / 120.0f;
        scroll_target_ = std::clamp(scroll_target_ + notches * 3.0f,
                                    0.0f, max_scroll);
        // Scrolling away from the tail pauses follow; scrolling back
        // to the bottom resumes it — position-driven, not mode-driven.
        const bool at_bottom = scroll_target_ < 0.5f;
        if (at_bottom && !follow_) {
            follow_ = true;
            pending_new_ = 0;
        } else if (!at_bottom && follow_) {
            follow_ = false;
        }
        Invalidate();
        return true;
    }
    if (event.type == Event::Type::KeyDown) {
        if (event.key == KeyCode::End) {
            scroll_target_ = 0.0f;
            follow_ = true;
            pending_new_ = 0;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Home) {
            scroll_target_ = max_scroll;
            follow_ = false;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::PageUp || event.key == KeyCode::PageDown) {
            const float delta = visible *
                (event.key == KeyCode::PageUp ? 1.0f : -1.0f);
            scroll_target_ = std::clamp(scroll_target_ + delta,
                                        0.0f, max_scroll);
            follow_ = scroll_target_ < 0.5f;
            if (follow_) pending_new_ = 0;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::ArrowUp || event.key == KeyCode::ArrowDown) {
            scroll_target_ = std::clamp(
                scroll_target_ +
                    (event.key == KeyCode::ArrowUp ? 1.0f : -1.0f),
                0.0f, max_scroll);
            follow_ = scroll_target_ < 0.5f;
            if (follow_) pending_new_ = 0;
            Invalidate();
            return true;
        }
    }
    if (event.type == Event::Type::Click) {
        // Clicking the "N new lines" pill jumps to the tail.
        if (!follow_ && pending_new_ > 0) {
            Rendering::TextStyle ps;
            ps.size = 10.5f;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &ps);
            char buf[40];
            std::snprintf(buf, sizeof(buf), "%d new lines", pending_new_);
            const float tw = 100.0f;  // generous hit zone
            const Layout::Rect pill{b.x + (b.width - tw) * 0.5f,
                                    b.Bottom() - 30.0f, tw, 22.0f};
            if (pill.Contains(event.position)) {
                scroll_target_ = 0.0f;
                follow_ = true;
                pending_new_ = 0;
                Invalidate();
                return true;
            }
        }
    }
    return false;
}

void LogViewer::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    renderer.FillRect(b, tokens.surface, tokens.radius_small);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_small);
    renderer.PushClip(b);

    const float visible =
        std::max(1.0f, (b.height - 2.0f * kPadY) / kLineHeight);
    const int total = static_cast<int>(lines_.size());
    // Bottom-anchored: the last visible line sits at the bottom.
    const int last_visible =
        std::min(total, total - static_cast<int>(scroll_));
    const int first_visible =
        std::max(0, last_visible - static_cast<int>(std::ceil(visible)) - 1);

    Rendering::TextStyle base;
    base.size = 11.5f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &base);
    for (int i = first_visible; i < last_visible; ++i) {
        const auto& line = lines_[i];
        const float ly = b.Bottom() - kPadY -
            static_cast<float>(last_visible - i) * kLineHeight;
        Theme::Color color = tokens.foreground;
        switch (line.level) {
            case Level::Error:
                color = {0.88f, 0.3f, 0.25f, 1.0f};
                break;
            case Level::Warn:
                color = {0.92f, 0.7f, 0.2f, 1.0f};
                break;
            case Level::Debug:
                color = tokens.muted;
                break;
            default:
                break;
        }
        base.color = color;
        renderer.DrawText(line.text,
                          {b.x + kPadX, ly, b.width - 2.0f * kPadX,
                           kLineHeight},
                          base);
    }

    // Edge fades, but only where content genuinely continues — the
    // craft rule: a fade painted unconditionally is a lie half the
    // time, claiming rows that don't exist. Faded toward the surface
    // color in stacked bands.
    {
        const float visible_count =
            (b.height - 2.0f * kPadY) / kLineHeight;
        const bool more_above =
            scroll_ + visible_count < static_cast<float>(total) - 0.5f;
        const bool more_below = scroll_ > 0.5f;
        for (int band = 0; band < 4; ++band) {
            const float alpha = 0.5f * static_cast<float>(band + 1) / 4.0f;
            Theme::Color fade = tokens.surface;
            fade.a = alpha;
            if (more_above) {
                renderer.FillRect(
                    {b.x, b.y + static_cast<float>(3 - band) * 4.0f, b.width,
                     4.0f},
                    fade, 0.0f);
            }
            if (more_below) {
                renderer.FillRect(
                    {b.x, b.Bottom() - static_cast<float>(band + 1) * 4.0f,
                     b.width, 4.0f},
                    fade, 0.0f);
            }
        }
    }

    // "N new lines" pill floating at the bottom when follow is paused —
    // the tail-reflex every streaming viewer converged on.
    if (!follow_ && pending_new_ > 0) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%d new lines", pending_new_);
        Rendering::TextStyle ps;
        ps.size = 10.5f;
        ps.color = tokens.accent_foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &ps);
        const float tw = renderer.MeasureText(buf, ps).width;
        const float pw = tw + 18.0f;
        const Layout::Rect pill{b.x + (b.width - pw) * 0.5f,
                                b.Bottom() - 30.0f, pw, 22.0f};
        renderer.FillRect(pill, tokens.accent, 11.0f);
        renderer.DrawText(buf,
                          {pill.x + 9.0f, pill.y + 4.0f, tw + 1.0f, 16.0f},
                          ps);
    }
    renderer.PopClip();
}

Layout::Size LogViewer::GetMinSize() const { return {180.0f, 80.0f}; }
Layout::Size LogViewer::GetPreferredSize() const { return {480.0f, 260.0f}; }
Layout::Size LogViewer::GetMaxSize() const { return {100000.0f, 100000.0f}; }

} // namespace XER::UI::Widgets
