#include "bar_list.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kRowHeight = 26.0f;
constexpr float kRowGap = 4.0f;
} // namespace

BarList::BarList() = default;

std::shared_ptr<BarList> BarList::Create() {
    return std::shared_ptr<BarList>(new BarList());
}

void BarList::SetRows(std::vector<Row> rows) {
    rows_ = std::move(rows);
    animated_.assign(rows_.size(), 0.0f);
    Invalidate();
}

void BarList::SetUnit(std::string unit) {
    unit_ = std::move(unit);
    Invalidate();
}

void BarList::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size BarList::GetMinSize() const { return {140.0f, kRowHeight}; }
Layout::Size BarList::GetPreferredSize() const { return {280.0f, 5 * (kRowHeight + kRowGap)}; }
Layout::Size BarList::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void BarList::Tick(double dt_seconds) {
    bool any = false;
    for (std::size_t i = 0; i < animated_.size(); ++i) {
        if (animated_[i] < 1.0f) {
            animated_[i] = std::min(1.0f, animated_[i] +
                static_cast<float>(dt_seconds) * 2.5f);
            any = true;
        }
    }
    if (any) Invalidate();
}

bool BarList::HandleEvent(const Event&) {
    return false;
}

void BarList::Render(Rendering::Renderer& renderer,
                     const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || rows_.empty()) return;

    float max_value = 0.0f;
    for (const auto& row : rows_) max_value = std::max(max_value, row.value);
    if (max_value <= 0.0f) max_value = 1.0f;

    Rendering::TextStyle label_style;
    label_style.size = 11.0f;
    label_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &label_style);
    Rendering::TextStyle value_style;
    value_style.size = 11.0f;
    value_style.weight = 600;
    value_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &value_style);

    float y = b.y;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (y + kRowHeight > b.y + b.height) break;
        const Layout::Rect row_rect{b.x, y, b.width, kRowHeight};

        // Proportional bar filling behind the row content, animated in.
        const float frac = rows_[i].value / max_value;
        const float anim = i < animated_.size() ? animated_[i] : 1.0f;
        Theme::Color bar = tokens.accent;
        bar.a *= 0.18f;
        renderer.FillRect({row_rect.x, row_rect.y + 2.0f,
                           row_rect.width * frac * anim, row_rect.height - 4.0f},
                          bar, 3.0f);

        // Label inside the bar area, value right-aligned outside it.
        renderer.DrawText(rows_[i].label,
                          {row_rect.x + 8.0f, row_rect.y + (kRowHeight - 14.0f) * 0.5f,
                           row_rect.width * 0.7f, 14.0f}, label_style);
        char num[32];
        std::snprintf(num, sizeof(num), "%g%s", static_cast<double>(rows_[i].value), unit_.c_str());
        const auto measured = renderer.MeasureText(num, value_style);
        renderer.DrawText(num, {row_rect.x + row_rect.width - measured.width - 4.0f,
                                row_rect.y + (kRowHeight - measured.height) * 0.5f,
                                measured.width + 1.0f, measured.height + 1.0f}, value_style);

        y += kRowHeight + kRowGap;
    }
}

} // namespace XER::UI::Widgets
