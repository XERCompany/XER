#include "widgets/event_feed.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPadX = 12.0f;
constexpr float kPadY = 10.0f;
constexpr float kRailX = 8.0f;      // rail offset inside the padding
constexpr float kDotSize = 8.0f;
constexpr float kEntryGap = 14.0f;
constexpr float kTitleHeight = 17.0f;
constexpr float kDetailHeight = 14.0f;
constexpr float kTimeHeight = 13.0f;
} // namespace

EventFeed::EventFeed() {
    SetFocusable(true);
}

std::shared_ptr<EventFeed> EventFeed::Create() {
    return std::shared_ptr<EventFeed>(new EventFeed());
}

void EventFeed::SetEntries(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    scroll_ = 0.0f;
    Invalidate();
}

void EventFeed::PrependEntry(Entry entry) {
    entries_.insert(entries_.begin(), std::move(entry));
    Invalidate();
}

void EventFeed::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool EventFeed::HandleEvent(const Event& event) {
    if (event.type == Event::Type::MouseWheel) {
        const auto b = GetBounds();
        if (!b.Contains(event.position)) return false;
        float total = 2.0f * kPadY;
        for (const auto& e : entries_) {
            total += kTitleHeight + kTimeHeight +
                     (e.detail.empty() ? 0.0f : kDetailHeight) + kEntryGap;
        }
        const float max_scroll =
            std::max(0.0f, total - b.height);
        scroll_ = std::clamp(scroll_ - event.wheel_delta / 120.0f * 24.0f,
                             0.0f, max_scroll);
        Invalidate();
        return true;
    }
    return false;
}

void EventFeed::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    renderer.PushClip(b);

    const float text_x = b.x + kPadX + kRailX + kDotSize + 10.0f;
    const float text_w = b.Right() - kPadX - text_x;
    float y = b.y + kPadY - scroll_;

    // The connecting rail runs the full feed behind the dots.
    const float rail_cx = b.x + kPadX + kRailX + kDotSize * 0.5f - 1.0f;
    if (!entries_.empty()) {
        Theme::Color rail = tokens.border;
        renderer.FillRect({rail_cx, b.y + kPadY, 1.5f, b.height - 2.0f * kPadY},
                          rail, 0.75f);
    }

    for (const auto& entry : entries_) {
        const float entry_height = kTitleHeight + kTimeHeight +
            (entry.detail.empty() ? 0.0f : kDetailHeight);
        if (y + entry_height < b.y || y > b.Bottom()) {
            y += entry_height + kEntryGap;
            continue;
        }

        // Severity dot ringed in the surface so it stands off the rail.
        Theme::Color dot;
        switch (entry.severity) {
            case Severity::Critical: dot = {0.88f, 0.25f, 0.2f, 1.0f}; break;
            case Severity::Warning:  dot = {0.95f, 0.7f, 0.15f, 1.0f}; break;
            case Severity::Resolved: dot = {0.2f, 0.72f, 0.4f, 1.0f}; break;
            default:                 dot = tokens.accent; break;
        }
        const float dx = b.x + kPadX + kRailX;
        const float dy = y + 3.0f;
        renderer.FillRect({dx - 2.0f, dy - 2.0f, kDotSize + 4.0f,
                           kDotSize + 4.0f},
                          tokens.surface, (kDotSize + 4.0f) * 0.5f);
        renderer.FillRect({dx, dy, kDotSize, kDotSize}, dot,
                          kDotSize * 0.5f);

        Rendering::TextStyle title_style;
        title_style.size = 12.5f;
        title_style.weight = 500;
        title_style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &title_style);
        renderer.DrawText(entry.title, {text_x, y, text_w, kTitleHeight},
                          title_style);
        float ty = y + kTitleHeight;

        if (!entry.detail.empty()) {
            Rendering::TextStyle detail_style;
            detail_style.size = 11.0f;
            detail_style.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &detail_style);
            renderer.DrawText(entry.detail, {text_x, ty, text_w, kDetailHeight},
                              detail_style);
            ty += kDetailHeight;
        }

        Rendering::TextStyle time_style;
        time_style.size = 10.0f;
        time_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &time_style);
        renderer.DrawText(entry.timestamp, {text_x, ty, text_w, kTimeHeight},
                          time_style);

        y += entry_height + kEntryGap;
    }
    renderer.PopClip();
}

Layout::Size EventFeed::GetMinSize() const { return {200.0f, 90.0f}; }
Layout::Size EventFeed::GetPreferredSize() const { return {380.0f, 280.0f}; }
Layout::Size EventFeed::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
