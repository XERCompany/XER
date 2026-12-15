#include "toast.h"
#include "style/style_values.h"

#include <algorithm>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kWidth = 320.0f;
constexpr float kMinHeight = 56.0f;
constexpr float kGap = 8.0f;
constexpr float kMargin = 16.0f;
constexpr float kPadding = 12.0f;
constexpr double kEnterSeconds = 0.18;
} // namespace

Toast::Toast() = default;

std::shared_ptr<Toast> Toast::Create() {
    return std::shared_ptr<Toast>(new Toast());
}

void Toast::Push(std::string title, std::string message, Options options) {
    Entry e;
    e.title = std::move(title);
    e.message = std::move(message);
    e.severity = options.severity;
    e.action_label = options.action_label;
    e.on_action = std::move(options.on_action);
    if (options.lifetime != 0.0) {
        e.lifetime = options.lifetime;
    } else {
        // Reading-time default: 5s floor plus a second per ~20 extra
        // characters of message, so a long message never vanishes
        // mid-read. The "read it twice" heuristic from the guidelines.
        e.lifetime = 5.0 + std::min(5.0, e.message.size() / 20.0 * 1.0);
    }
    if (static_cast<int>(visible_.size()) < kMaxVisible) {
        visible_.push_back(std::move(e));
    } else {
        // Excess waits in queue — never a ceiling-high stack.
        queued_.push_back(std::move(e));
    }
    Invalidate();
}

void Toast::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size Toast::GetMinSize() const { return {0.0f, 0.0f}; }
Layout::Size Toast::GetPreferredSize() const { return {100000.0f, 100000.0f}; }
Layout::Size Toast::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void Toast::Tick(double dt_seconds) {
    bool dirty = false;
    for (int i = 0; i < static_cast<int>(visible_.size()); ++i) {
        Entry& e = visible_[i];
        if (e.enter < 1.0) {
            e.enter = std::min(1.0, e.enter + dt_seconds / kEnterSeconds);
            dirty = true;
        }
        // Hovered/focused toasts hold their dismissal — the classic
        // sin is disappearing under the user's cursor.
        if (i == hover_index_) continue;
        e.age += dt_seconds;
        dirty = true;
    }
    for (auto it = visible_.begin(); it != visible_.end();) {
        if (it->lifetime > 0.0 && it->age >= it->lifetime) {
            it = visible_.erase(it);
            dirty = true;
        } else {
            ++it;
        }
    }
    // Promote queued entries into freed slots.
    while (!queued_.empty() && static_cast<int>(visible_.size()) < kMaxVisible) {
        visible_.push_back(std::move(queued_.front()));
        queued_.pop_front();
        dirty = true;
    }
    if (dirty) Invalidate();
}

bool Toast::HandleEvent(const Event& event) {
    const auto b = GetBounds();
    if (event.type == Event::Type::MouseMove || event.type == Event::Type::MouseDown ||
        event.type == Event::Type::Click) {
        // Hit-test entries bottom-up from the corner stack.
        float y = b.y + b.height - kMargin;
        hover_index_ = -1;
        for (int i = static_cast<int>(visible_.size()) - 1; i >= 0; --i) {
            const float height = kMinHeight + (visible_[i].message.empty() ? 0.0f : 18.0f);
            y -= height;
            const Layout::Rect r{b.x + b.width - kWidth - kMargin, y, kWidth, height};
            if (r.Contains(event.position)) {
                hover_index_ = i;
                if (event.type == Event::Type::Click) {
                    // Action button strip at the right edge: clicking it
                    // invokes the action and dismisses; anywhere else
                    // just dismisses — the universal gesture.
                    bool action_hit = false;
                    if (!visible_[i].action_label.empty()) {
                        const Layout::Rect ar{r.x + r.width - 72.0f, r.y, 72.0f, r.height};
                        action_hit = ar.Contains(event.position);
                    }
                    if (action_hit && visible_[i].on_action) {
                        visible_[i].on_action();
                    }
                    visible_.erase(visible_.begin() + i);
                    Invalidate();
                }
                y -= kGap;
                return true;
            }
            y -= kGap;
        }
    }
    return false;  // pass-through when no toast is hit: the manager
                   // must not block the UI beneath it
}

void Toast::Render(Rendering::Renderer& renderer,
                   const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || visible_.empty()) return;

    float y = b.y + b.height - kMargin;
    for (int i = static_cast<int>(visible_.size()) - 1; i >= 0; --i) {
        const Entry& e = visible_[i];
        const float height = kMinHeight + (e.message.empty() ? 0.0f : 18.0f);
        y -= height;

        // Slide in from the right edge, easing out.
        const float t = static_cast<float>(e.enter);
        const float ease = 1.0f - (1.0f - t) * (1.0f - t);
        const float x = b.x + b.width - kWidth - kMargin + (1.0f - ease) * kWidth * 0.6f;
        const Layout::Rect r{x, y, kWidth, height};

        Theme::Color bg = tokens.surface;
        renderer.FillRect(r, bg, tokens.radius_medium);
        renderer.StrokeRect(r, tokens.border, 1.0f, tokens.radius_medium);

        // Severity accent bar on the left edge.
        Theme::Color accent = tokens.accent;
        switch (e.severity) {
        case Severity::Success: accent = {0.25f, 0.75f, 0.35f, 1.0f}; break;
        case Severity::Warning: accent = {0.95f, 0.7f, 0.1f, 1.0f}; break;
        case Severity::Error:   accent = {0.9f, 0.25f, 0.2f, 1.0f}; break;
        case Severity::Info:    break;
        }
        renderer.FillRect({r.x, r.y + 4.0f, 3.0f, r.height - 8.0f}, accent, 1.5f);

        Rendering::TextStyle title_style;
        title_style.size = 12.0f;
        title_style.weight = 600;
        title_style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &title_style);
        renderer.DrawText(e.title, {r.x + kPadding, r.y + 8.0f,
                                    r.width - kPadding * 2.0f, 16.0f}, title_style);
        if (!e.message.empty()) {
            Rendering::TextStyle msg_style;
            msg_style.size = 11.0f;
            msg_style.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &msg_style);
            renderer.DrawText(e.message, {r.x + kPadding, r.y + 26.0f,
                                          r.width - kPadding * 2.0f, 14.0f}, msg_style);
        }

        // Inline action at the right edge — accent-colored, underlined
        // weight as the single action of a snackbar.
        if (!e.action_label.empty()) {
            Rendering::TextStyle action_style;
            action_style.size = 11.0f;
            action_style.weight = 600;
            action_style.color = tokens.accent;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &action_style);
            const auto am = renderer.MeasureText(e.action_label, action_style);
            renderer.DrawText(e.action_label,
                              {r.x + r.width - am.width - 14.0f,
                               r.y + (r.height - am.height) * 0.5f,
                               am.width + 1.0f, am.height + 1.0f}, action_style);
        }

        // Lifetime progress drain along the bottom — visible time
        // remaining is what makes auto-dismiss feel fair rather than
        // arbitrary. Sticky toasts show no drain.
        if (e.lifetime > 0.0) {
            const float frac = 1.0f - static_cast<float>(std::min(1.0, e.age / e.lifetime));
            Theme::Color drain = tokens.accent;
            drain.a *= 0.35f;
            renderer.FillRect({r.x + 4.0f, r.y + r.height - 3.0f,
                               (r.width - 8.0f) * frac, 2.0f}, drain, 1.0f);
        }

        y -= kGap;
    }
}

} // namespace XER::UI::Widgets
