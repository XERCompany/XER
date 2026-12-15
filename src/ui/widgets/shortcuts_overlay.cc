#include "shortcuts_overlay.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kRowHeight = 26.0f;
constexpr float kGroupHeaderHeight = 30.0f;
constexpr float kChipPadding = 5.0f;
constexpr float kChipHeight = 18.0f;
} // namespace

ShortcutsOverlay::ShortcutsOverlay() {
    SetFocusable(true);
}

std::shared_ptr<ShortcutsOverlay> ShortcutsOverlay::Create() {
    return std::shared_ptr<ShortcutsOverlay>(new ShortcutsOverlay());
}

void ShortcutsOverlay::SetGroups(std::vector<Group> groups) {
    groups_ = std::move(groups);
    Invalidate();
}

void ShortcutsOverlay::Open() {
    open_ = true;
    scroll_ = 0.0f;
    Invalidate();
}

void ShortcutsOverlay::Close() {
    if (!open_) return;
    open_ = false;
    if (GetTree() != nullptr) HideOverlay();
}

void ShortcutsOverlay::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size ShortcutsOverlay::GetMinSize() const { return {200.0f, 100.0f}; }
Layout::Size ShortcutsOverlay::GetPreferredSize() const { return {460.0f, 420.0f}; }
Layout::Size ShortcutsOverlay::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void ShortcutsOverlay::Tick(double) {}

bool ShortcutsOverlay::HandleEvent(const Event& event) {
    if (!open_) return false;
    const auto b = GetBounds();
    const float w = std::min(460.0f, b.width - 80.0f);
    const float h = std::min(480.0f, b.height - 100.0f);
    const Layout::Rect panel{b.x + (b.width - w) * 0.5f,
                             b.y + (b.height - h) * 0.35f, w, h};

    switch (event.type) {
    case Event::Type::Click: {
        if (!panel.Contains(event.position)) {
            Close();
        }
        return true;
    }
    case Event::Type::KeyDown:
        if (event.key == KeyCode::Escape) {
            Close();
        }
        return true;  // modal
    case Event::Type::MouseWheel: {
        scroll_ = std::max(0.0f, scroll_ -
            static_cast<float>(event.wheel_delta) / 120.0f * kRowHeight * 3.0f);
        Invalidate();
        return true;
    }
    default:
        return true;  // modal: consume everything
    }
}

void ShortcutsOverlay::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    if (!open_) return;
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    // Dimmed backdrop.
    Theme::Color dim = tokens.background;
    dim.a *= 0.5f;
    renderer.FillRect(b, dim, 0.0f);

    const float w = std::min(460.0f, b.width - 80.0f);
    const float h = std::min(480.0f, b.height - 100.0f);
    const Layout::Rect panel{b.x + (b.width - w) * 0.5f,
                             b.y + (b.height - h) * 0.35f, w, h};
    renderer.FillRect(panel, tokens.surface, tokens.radius_large);
    renderer.StrokeRect(panel, tokens.border, 1.0f, tokens.radius_large);

    // Title.
    Rendering::TextStyle title_style;
    title_style.size = 14.0f;
    title_style.weight = 600;
    title_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &title_style);
    renderer.DrawText("Keyboard shortcuts",
                      {panel.x + 16.0f, panel.y + 12.0f, panel.width - 32.0f, 20.0f},
                      title_style);

    // Grouped rows.
    const Layout::Rect list{panel.x + 8.0f, panel.y + 44.0f,
                            panel.width - 16.0f, panel.height - 52.0f};
    renderer.PushClip(list);
    float y = list.y - scroll_;
    for (const auto& group : groups_) {
        Rendering::TextStyle gh_style;
        gh_style.size = 10.0f;
        gh_style.weight = 600;
        gh_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &gh_style);
        if (y + kGroupHeaderHeight > list.y && y < list.y + list.height) {
            renderer.DrawText(group.area, {list.x + 8.0f, y + 8.0f, 200.0f, 16.0f},
                              gh_style);
        }
        y += kGroupHeaderHeight;
        for (const auto& entry : group.entries) {
            if (y + kRowHeight > list.y && y < list.y + list.height) {
                Rendering::TextStyle action_style;
                action_style.size = 12.0f;
                action_style.color = tokens.foreground;
                if (const auto xer_css_computed = GetComputedStyle())
                    CSS::ApplyCssTextOverrides(*xer_css_computed, &action_style);
                renderer.DrawText(entry.action,
                                  {list.x + 8.0f, y + 4.0f, list.width - 160.0f, 18.0f},
                                  action_style);
                // Key chips at the right — split chord on '+' so each
                // press reads as its own keycap.
                float chip_x = list.x + list.width - 12.0f;
                std::vector<std::string> keys;
                std::string cur;
                for (const char c : entry.keys) {
                    if (c == '+') {
                        keys.push_back(cur);
                        cur.clear();
                    } else {
                        cur += c;
                    }
                }
                keys.push_back(cur);
                Rendering::TextStyle key_style;
                key_style.size = 10.0f;
                key_style.weight = 500;
                key_style.color = tokens.foreground;
                if (const auto xer_css_computed = GetComputedStyle())
                    CSS::ApplyCssTextOverrides(*xer_css_computed, &key_style);
                for (auto it = keys.rbegin(); it != keys.rend(); ++it) {
                    const auto measured = renderer.MeasureText(*it, key_style);
                    const float chip_w = measured.width + kChipPadding * 2.0f;
                    chip_x -= chip_w;
                    const float chip_y = y + (kRowHeight - kChipHeight) * 0.5f;
                    renderer.FillRect({chip_x, chip_y, chip_w, kChipHeight},
                                      tokens.secondary, 3.0f);
                    renderer.StrokeRect({chip_x, chip_y, chip_w, kChipHeight},
                                        tokens.border, 1.0f, 3.0f);
                    renderer.DrawText(*it,
                                      {chip_x + kChipPadding,
                                       y + (kRowHeight - measured.height) * 0.5f,
                                       measured.width + 1.0f, measured.height + 1.0f},
                                      key_style);
                    chip_x -= 4.0f;
                }
            }
            y += kRowHeight;
        }
    }
    renderer.PopClip();
}

} // namespace XER::UI::Widgets
