#include "stepper.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kCircle = 24.0f;
constexpr float kLabelGap = 6.0f;
} // namespace

Stepper::Stepper() = default;

std::shared_ptr<Stepper> Stepper::Create() {
    return std::shared_ptr<Stepper>(new Stepper());
}

void Stepper::SetSteps(std::vector<std::string> labels) {
    steps_ = std::move(labels);
    current_ = std::clamp(current_, 0, static_cast<int>(steps_.size()) - 1);
    Invalidate();
}

void Stepper::SetCurrent(int current) {
    current_ = std::clamp(current, 0, static_cast<int>(steps_.size()) - 1);
    Invalidate();
}

void Stepper::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size Stepper::GetMinSize() const { return {160.0f, 56.0f}; }
Layout::Size Stepper::GetPreferredSize() const { return {480.0f, 64.0f}; }
Layout::Size Stepper::GetMaxSize() const { return {100000.0f, 96.0f}; }

void Stepper::Tick(double) {}

bool Stepper::HandleEvent(const Event&) {
    return false;
}

void Stepper::Render(Rendering::Renderer& renderer,
                     const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    const int count = static_cast<int>(steps_.size());
    if (count == 0 || b.width <= 0.0f) return;

    // Even spacing: circles distributed across the width, connectors
    // in the gaps.
    const float slot = b.width / count;
    const float cy = b.y + kCircle * 0.5f + 4.0f;

    Rendering::TextStyle num_style;
    num_style.size = 11.0f;
    num_style.weight = 600;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &num_style);

    for (int i = 0; i < count; ++i) {
        const float cx = b.x + slot * (i + 0.5f);
        const Layout::Rect circle{cx - kCircle * 0.5f, cy - kCircle * 0.5f, kCircle, kCircle};

        // Connector to the previous step, filled when the previous
        // step is complete — the line "fills up" as the process
        // advances, which is what makes progress readable at a glance.
        if (i > 0) {
            const float prev_cx = b.x + slot * (i - 0.5f);
            const bool filled = i <= current_;
            renderer.DrawLine({prev_cx + kCircle * 0.5f + 2.0f, cy},
                              {cx - kCircle * 0.5f - 2.0f, cy},
                              filled ? tokens.accent : tokens.border, 2.0f);
        }

        if (i < current_) {
            // Complete: filled with a checkmark.
            renderer.FillRect(circle, tokens.accent, kCircle * 0.5f);
            const float mx = cx - 5.0f, my = cy;
            renderer.DrawLine({mx, my}, {cx - 1.0f, cy + 4.0f},
                              tokens.accent_foreground, 2.0f);
            renderer.DrawLine({cx - 1.0f, cy + 4.0f}, {cx + 6.0f, cy - 4.0f},
                              tokens.accent_foreground, 2.0f);
        } else if (i == current_) {
            // Current: filled with the number in the accent foreground.
            renderer.FillRect(circle, tokens.accent, kCircle * 0.5f);
            num_style.color = tokens.accent_foreground;
            const std::string num = std::to_string(i + 1);
            const auto measured = renderer.MeasureText(num, num_style);
            renderer.DrawText(num, {cx - measured.width * 0.5f, cy - measured.height * 0.5f,
                                    measured.width + 1.0f, measured.height + 1.0f}, num_style);
        } else {
            // Upcoming: ghost outline, muted number.
            renderer.FillRect(circle, tokens.surface, kCircle * 0.5f);
            renderer.StrokeRect(circle, tokens.border, 1.0f, kCircle * 0.5f);
            num_style.color = tokens.muted;
            const std::string num = std::to_string(i + 1);
            const auto measured = renderer.MeasureText(num, num_style);
            renderer.DrawText(num, {cx - measured.width * 0.5f, cy - measured.height * 0.5f,
                                    measured.width + 1.0f, measured.height + 1.0f}, num_style);
        }

        // Label under the circle, centered in the slot.
        Rendering::TextStyle label_style;
        label_style.size = 10.0f;
        label_style.color = i <= current_ ? tokens.foreground : tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &label_style);
        const auto measured = renderer.MeasureText(steps_[i], label_style);
        const float lx = std::max(b.x, cx - measured.width * 0.5f);
        renderer.DrawText(steps_[i], {lx, cy + kCircle * 0.5f + kLabelGap,
                                      measured.width + 2.0f, measured.height + 2.0f}, label_style);
    }
}

} // namespace XER::UI::Widgets
