#include "widgets/checklist.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPadX = 14.0f;
constexpr float kPadY = 12.0f;
constexpr float kHeaderHeight = 24.0f;
constexpr float kBarHeight = 6.0f;
constexpr float kRowHeight = 34.0f;
constexpr float kCheckSize = 16.0f;
} // namespace

Checklist::Checklist() = default;

std::shared_ptr<Checklist> Checklist::Create() {
    return std::shared_ptr<Checklist>(new Checklist());
}

void Checklist::SetTitle(std::string title) {
    title_ = std::move(title);
    Invalidate();
}

void Checklist::SetItems(std::vector<Item> items) {
    items_ = std::move(items);
    Invalidate();
}

void Checklist::SetItemDone(const std::string& id, bool done) {
    for (auto& item : items_) {
        if (item.id == id) {
            item.done = done;
            Invalidate();
            return;
        }
    }
}

void Checklist::SetOnToggle(std::function<void(const std::string&, bool)> cb) {
    on_toggle_ = std::move(cb);
}

void Checklist::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void Checklist::Tick(double dt_seconds) {
    int required = 0, done = 0;
    for (const auto& item : items_) {
        if (!item.optional) {
            ++required;
            if (item.done) ++done;
        }
    }
    // The required-only denominator rule; a fully-optional list falls
    // back to counting everything rather than dividing by zero.
    if (required == 0) {
        for (const auto& item : items_) {
            ++required;
            if (item.done) ++done;
        }
    }
    const float target =
        required == 0 ? 0.0f : static_cast<float>(done) / required;
    if (std::fabs(progress_anim_ - target) > 0.001f) {
        // Ease toward the new fraction — completion reads as motion.
        progress_anim_ += (target - progress_anim_) *
            std::min(1.0f, static_cast<float>(dt_seconds) * 5.0f);
        Invalidate();
    }
}

bool Checklist::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    if (event.type == Event::Type::Click) {
        const auto b = GetBounds();
        const float rows_top = b.y + kPadY + kHeaderHeight + kBarHeight + 8.0f;
        const auto& p = event.position;
        if (p.x < b.x + kPadX || p.x > b.Right() - kPadX) return false;
        const int row = static_cast<int>((p.y - rows_top) / kRowHeight);
        if (row >= 0 && row < static_cast<int>(items_.size()) &&
            p.y >= rows_top) {
            auto& item = items_[row];
            item.done = !item.done;
            if (on_toggle_) on_toggle_(item.id, item.done);
            Invalidate();
            return true;
        }
        return false;
    }
    if (event.type == Event::Type::MouseMove) {
        const auto b = GetBounds();
        const float rows_top = b.y + kPadY + kHeaderHeight + kBarHeight + 8.0f;
        const auto& p = event.position;
        int row = -1;
        if (p.y >= rows_top && p.x >= b.x && p.x <= b.Right()) {
            row = static_cast<int>((p.y - rows_top) / kRowHeight);
            if (row >= static_cast<int>(items_.size())) row = -1;
        }
        if (row != hovered_row_) {
            hovered_row_ = row;
            Invalidate();
        }
        return row >= 0;
    }
    return false;
}

void Checklist::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    renderer.FillRect(b, tokens.surface, tokens.radius_medium);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);

    int required = 0, done = 0;
    for (const auto& item : items_) {
        if (!item.optional) {
            ++required;
            if (item.done) ++done;
        }
    }
    if (required == 0) {
        for (const auto& item : items_) {
            ++required;
            if (item.done) ++done;
        }
    }

    // Header: title left, "3 of 5 complete" right.
    float y = b.y + kPadY;
    Rendering::TextStyle title_style;
    title_style.size = 13.0f;
    title_style.weight = 600;
    title_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &title_style);
    renderer.DrawText(title_, {b.x + kPadX, y, b.width * 0.6f, kHeaderHeight},
                      title_style);

    char count_buf[32];
    std::snprintf(count_buf, sizeof(count_buf), "%d of %d complete",
                  done, required);
    Rendering::TextStyle count_style;
    count_style.size = 11.0f;
    count_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &count_style);
    const float cw = renderer.MeasureText(count_buf, count_style).width;
    renderer.DrawText(count_buf,
                      {b.Right() - kPadX - cw, y + 4.0f, cw + 1.0f,
                       kHeaderHeight - 6.0f},
                      count_style);
    y += kHeaderHeight;

    // Progress bar: animated fill.
    const Layout::Rect bar{b.x + kPadX, y + 2.0f,
                           b.width - 2.0f * kPadX, kBarHeight};
    renderer.FillRect(bar, tokens.secondary, kBarHeight * 0.5f);
    if (progress_anim_ > 0.001f) {
        renderer.FillRect({bar.x, bar.y, bar.width * progress_anim_,
                           bar.height},
                          tokens.accent, kBarHeight * 0.5f);
    }
    y += kBarHeight + 8.0f;

    // Rows.
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        if (y + kRowHeight > b.Bottom()) break;
        const Layout::Rect row{b.x + kPadX * 0.5f, y,
                               b.width - kPadX, kRowHeight};
        if (static_cast<int>(i) == hovered_row_) {
            renderer.FillRect(row, tokens.hover, tokens.radius_small);
        }

        // Checkbox circle.
        const float cx = row.x + 8.0f;
        const float cy = y + (kRowHeight - kCheckSize) * 0.5f;
        const Layout::Rect check{cx, cy, kCheckSize, kCheckSize};
        if (item.done) {
            renderer.FillRect(check, tokens.accent, kCheckSize * 0.5f);
            // Checkmark strokes.
            const float mx = cx + kCheckSize * 0.5f;
            const float my = cy + kCheckSize * 0.5f;
            renderer.DrawLine({mx - 3.5f, my}, {mx - 0.8f, my + 2.8f},
                              tokens.accent_foreground, 1.6f);
            renderer.DrawLine({mx - 0.8f, my + 2.8f}, {mx + 4.0f, my - 3.0f},
                              tokens.accent_foreground, 1.6f);
        } else {
            renderer.StrokeRect(check, tokens.border, 1.5f,
                                kCheckSize * 0.5f);
        }

        // Title, struck through when done.
        Rendering::TextStyle row_style;
        row_style.size = 12.5f;
        row_style.color = item.done ? tokens.muted : tokens.foreground;
        row_style.weight = item.done ? 400 : 500;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &row_style);
        const float tx = cx + kCheckSize + 8.0f;
        renderer.DrawText(item.title,
                          {tx, y + 4.0f, row.Right() - tx - 60.0f,
                           kRowHeight - 8.0f},
                          row_style);
        if (item.done) {
            const float tw = renderer.MeasureText(item.title, row_style).width;
            renderer.DrawLine({tx, y + kRowHeight * 0.5f},
                              {tx + std::min(tw, row.Right() - tx - 60.0f),
                               y + kRowHeight * 0.5f},
                              tokens.muted, 1.0f);
        }

        // Optional badge — the marker that explains why the row doesn't
        // move the bar.
        if (item.optional) {
            Rendering::TextStyle badge_style;
            badge_style.size = 10.0f;
            badge_style.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &badge_style);
            const float bw =
                renderer.MeasureText("optional", badge_style).width;
            renderer.DrawText("optional",
                              {row.Right() - bw - 8.0f, y + 9.0f, bw + 1.0f,
                               kRowHeight - 12.0f},
                              badge_style);
        }
        y += kRowHeight;
    }
}

Layout::Size Checklist::GetMinSize() const { return {220.0f, 120.0f}; }

Layout::Size Checklist::GetPreferredSize() const {
    const float rows = static_cast<float>(items_.size()) * kRowHeight;
    return {320.0f, 2.0f * kPadY + kHeaderHeight + kBarHeight + 8.0f + rows};
}

Layout::Size Checklist::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
