#include "widgets/uptime_bar.h"

#include <algorithm>
#include <cstdio>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kBarHeight = 22.0f;
constexpr float kSegmentGap = 2.0f;
constexpr float kCaptionHeight = 16.0f;
constexpr float kCaptionGap = 4.0f;
constexpr float kRadius = 2.0f;
} // namespace

UptimeBar::UptimeBar() = default;

std::shared_ptr<UptimeBar> UptimeBar::Create() {
    return std::shared_ptr<UptimeBar>(new UptimeBar());
}

void UptimeBar::SetDays(std::vector<Day> days) {
    days_ = std::move(days);
    Invalidate();
}

void UptimeBar::SetOverallPercent(float percent) {
    overall_ = percent;
    Invalidate();
}

void UptimeBar::SetCaptionLeft(std::string caption) {
    caption_left_ = std::move(caption);
    Invalidate();
}

void UptimeBar::SetCaptionRight(std::string caption) {
    caption_right_ = std::move(caption);
    Invalidate();
}

void UptimeBar::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool UptimeBar::HandleEvent(const Event& event) {
    if (event.type != Event::Type::MouseMove || days_.empty()) {
        return false;
    }
    const auto b = GetBounds();
    const float seg_w =
        (b.width - kSegmentGap * static_cast<float>(days_.size() - 1)) /
        static_cast<float>(days_.size());
    const auto& p = event.position;
    int hit = -1;
    if (p.y >= b.y && p.y < b.y + kBarHeight &&
        p.x >= b.x && p.x < b.x + b.width && seg_w > 0.0f) {
        hit = std::clamp(
            static_cast<int>((p.x - b.x) / (seg_w + kSegmentGap)),
            0, static_cast<int>(days_.size()) - 1);
    }
    if (hit != hovered_day_) {
        hovered_day_ = hit;
        Invalidate();
    }
    return hit >= 0;
}

void UptimeBar::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || days_.empty()) return;

    const float seg_w =
        (b.width - kSegmentGap * static_cast<float>(days_.size() - 1)) /
        static_cast<float>(days_.size());
    if (seg_w <= 0.5f) return;

    for (std::size_t i = 0; i < days_.size(); ++i) {
        Theme::Color color;
        switch (days_[i].state) {
            case DayState::NoIncidents:
                color = {0.2f, 0.72f, 0.4f, 1.0f};
                break;
            case DayState::Degraded:
                color = {0.95f, 0.7f, 0.15f, 1.0f};
                break;
            case DayState::Outage:
                color = {0.88f, 0.25f, 0.2f, 1.0f};
                break;
            case DayState::NoData:
                color = tokens.secondary;
                break;
        }
        const float x = b.x + static_cast<float>(i) * (seg_w + kSegmentGap);
        Layout::Rect seg{x, b.y, seg_w, kBarHeight};
        if (static_cast<int>(i) == hovered_day_) {
            // Hovered segment brightens and lifts slightly — the only
            // interactive feedback this passive display needs.
            color.a = std::min(1.0f, color.a + 0.25f);
            seg.y -= 1.0f;
            seg.height += 2.0f;
        }
        renderer.FillRect(seg, color, kRadius);
    }

    // Caption row: overall percentage, left caption, right caption.
    const float cy = b.y + kBarHeight + kCaptionGap;
    Rendering::TextStyle pct_style;
    pct_style.size = 11.0f;
    pct_style.weight = 600;
    pct_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &pct_style);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.2f%% overall",
                  static_cast<double>(overall_));
    renderer.DrawText(buf, {b.x, cy, b.width * 0.4f, kCaptionHeight},
                      pct_style);

    Rendering::TextStyle cap_style;
    cap_style.size = 11.0f;
    cap_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &cap_style);
    // Captions hug the right end, "90 days ago" left of "Today".
    const float today_w =
        renderer.MeasureText(caption_right_, cap_style).width;
    const float ago_w =
        renderer.MeasureText(caption_left_, cap_style).width;
    renderer.DrawText(caption_right_,
                      {b.x + b.width - today_w, cy, today_w + 1.0f,
                       kCaptionHeight},
                      cap_style);
    renderer.DrawText(caption_left_,
                      {b.x + b.width - today_w - ago_w - 10.0f, cy,
                       ago_w + 1.0f, kCaptionHeight},
                      cap_style);

    // Hovered day label, drawn centered above the bar as a transient
    // readout — cheaper than a full tooltip layer for a passive strip.
    if (hovered_day_ >= 0 && hovered_day_ < static_cast<int>(days_.size()) &&
        !days_[hovered_day_].label.empty()) {
        Rendering::TextStyle tip_style;
        tip_style.size = 11.0f;
        tip_style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &tip_style);
        const std::string& label = days_[hovered_day_].label;
        const float lw = renderer.MeasureText(label, tip_style).width;
        const float seg_cx = b.x +
            static_cast<float>(hovered_day_) * (seg_w + kSegmentGap) +
            seg_w * 0.5f;
        float lx = std::clamp(seg_cx - lw * 0.5f - 6.0f, b.x,
                              b.x + b.width - lw - 12.0f);
        const Layout::Rect tip{lx, b.y - kCaptionHeight - 4.0f, lw + 12.0f,
                               kCaptionHeight + 4.0f};
        renderer.FillRect(tip, tokens.secondary, tokens.radius_small);
        renderer.DrawText(label,
                          {tip.x + 6.0f, tip.y + 2.0f, lw + 1.0f,
                           kCaptionHeight},
                          tip_style);
    }
}

Layout::Size UptimeBar::GetMinSize() const { return {160.0f, 44.0f}; }

Layout::Size UptimeBar::GetPreferredSize() const {
    return {420.0f, kBarHeight + kCaptionGap + kCaptionHeight};
}

Layout::Size UptimeBar::GetMaxSize() const { return {100000.0f, 60.0f}; }

} // namespace XER::UI::Widgets
