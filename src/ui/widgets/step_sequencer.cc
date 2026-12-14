#include "step_sequencer.h"

#include <algorithm>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kGutterWidth = 64.0f;  // row-label column
constexpr float kGap = 2.0f;
} // namespace

StepSequencer::StepSequencer() {
    SetFocusable(true);
    Resize(rows_, steps_);
}

std::shared_ptr<StepSequencer> StepSequencer::Create() {
    return std::shared_ptr<StepSequencer>(new StepSequencer());
}

void StepSequencer::Resize(int rows, int steps) {
    rows_ = std::clamp(rows, 1, 32);
    steps_ = std::clamp(steps, 1, 64);
    cells_.assign(static_cast<size_t>(rows_) * steps_, 0);
    row_labels_.assign(rows_, "");
    Invalidate();
}

void StepSequencer::SetCell(int row, int step, bool on) {
    if (row < 0 || row >= rows_ || step < 0 || step >= steps_) return;
    cells_[static_cast<size_t>(row) * steps_ + step] = on ? 1 : 0;
    Invalidate();
}

bool StepSequencer::GetCell(int row, int step) const {
    if (row < 0 || row >= rows_ || step < 0 || step >= steps_) return false;
    return cells_[static_cast<size_t>(row) * steps_ + step] != 0;
}

void StepSequencer::Clear() {
    std::fill(cells_.begin(), cells_.end(), 0);
    Invalidate();
}

void StepSequencer::SetRowLabel(int row, std::string label) {
    if (row < 0 || row >= rows_) return;
    row_labels_[row] = std::move(label);
    Invalidate();
}

void StepSequencer::SetPlayheadStep(int step) {
    if (step != playhead_step_) {
        playhead_step_ = step;
        Invalidate();
    }
}

void StepSequencer::SetOnPatternChange(std::function<void(int, int, bool)> callback) {
    on_change_ = std::move(callback);
}

void StepSequencer::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size StepSequencer::GetMinSize() const { return {160.0f, 60.0f}; }
Layout::Size StepSequencer::GetPreferredSize() const { return {420.0f, 140.0f}; }
Layout::Size StepSequencer::GetMaxSize() const { return {100000.0f, 100000.0f}; }

Layout::Rect StepSequencer::GridRect() const {
    return {bounds_.x + kGutterWidth, bounds_.y,
            std::max(1.0f, bounds_.width - kGutterWidth), bounds_.height};
}

bool StepSequencer::CellAt(const Layout::Point& pos, int& row, int& step) const {
    const auto grid = GridRect();
    if (!grid.Contains(pos)) return false;
    const float cell_w = grid.width / steps_;
    const float cell_h = grid.height / rows_;
    row = std::clamp(static_cast<int>((pos.y - grid.y) / cell_h), 0, rows_ - 1);
    step = std::clamp(static_cast<int>((pos.x - grid.x) / cell_w), 0, steps_ - 1);
    return true;
}

void StepSequencer::Tick(double) {}

bool StepSequencer::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::Blur) {
        dragging_ = false;
        return false;
    }

    switch (event.type) {
    case Event::Type::MouseDown: {
        if (event.mouse_button != MouseButton::Left) return false;
        int row, step;
        if (!CellAt(event.position, row, step)) return false;
        paint_state_ = !GetCell(row, step);
        dragging_ = true;
        SetCell(row, step, paint_state_);
        if (on_change_) {
            on_change_(row, step, paint_state_);
        }
        return true;
    }

    case Event::Type::MouseMove: {
        if (!dragging_ || event.mouse_button != MouseButton::Left) return false;
        int row, step;
        if (!CellAt(event.position, row, step)) return true;
        if (GetCell(row, step) != paint_state_) {
            SetCell(row, step, paint_state_);
            if (on_change_) {
                on_change_(row, step, paint_state_);
            }
        }
        return true;
    }

    case Event::Type::MouseUp:
        if (event.mouse_button == MouseButton::Left && dragging_) {
            dragging_ = false;
            return true;
        }
        return false;

    default:
        return false;
    }
}

void StepSequencer::Render(Rendering::Renderer& renderer,
                           const Theme::Tokens& tokens) {
    if (bounds_.width < 60.0f || bounds_.height < 30.0f) {
        return;
    }
    const bool enabled = IsEnabled();
    const Theme::Color accent = enabled ? tokens.accent : tokens.muted;
    const auto grid = GridRect();
    const float cell_w = grid.width / steps_;
    const float cell_h = grid.height / rows_;

    // Row labels in the gutter.
    Rendering::TextStyle label_style;
    label_style.size = 10.0f;
    label_style.color = tokens.muted;
    for (int r = 0; r < rows_; ++r) {
        if (row_labels_[r].empty()) continue;
        const float cy = bounds_.y + cell_h * r + cell_h * 0.5f;
        renderer.DrawText(row_labels_[r],
                          {bounds_.x + 4.0f, cy - 7.0f, kGutterWidth - 8.0f, 14.0f},
                          label_style);
    }

    // Cells. Beat groups (every 4 steps) separate visually — the
    // metrical grouping is how the grid is read.
    for (int s = 0; s < steps_; ++s) {
        for (int r = 0; r < rows_; ++r) {
            const float extra_gap = (s % 4 == 0 && s > 0) ? kGap * 2.0f : 0.0f;
            const Layout::Rect cell{
                grid.x + cell_w * s + kGap * 0.5f + extra_gap,
                grid.y + cell_h * r + kGap * 0.5f,
                std::max(1.0f, cell_w - kGap - extra_gap),
                std::max(1.0f, cell_h - kGap)};
            const bool on = GetCell(r, s);
            Theme::Color fill;
            if (on) {
                fill = accent;
            } else {
                fill = (s % 4 == 0) ? tokens.secondary : tokens.surface;
            }
            renderer.FillRect(cell, fill, 2.0f);
        }
    }

    // Playhead column highlight — over the cells, translucent so the
    // pattern reads through it.
    if (playhead_step_ >= 0 && playhead_step_ < steps_) {
        const float extra_gap = (playhead_step_ % 4 == 0 && playhead_step_ > 0)
            ? kGap * 2.0f : 0.0f;
        Theme::Color beam = tokens.foreground;
        beam.a *= 0.18f;
        const Layout::Rect col{
            grid.x + cell_w * playhead_step_ + extra_gap, grid.y,
            cell_w - extra_gap, grid.height};
        renderer.FillRect(col, beam, 1.0f);
    }

    if (IsFocusRingVisible()) {
        renderer.StrokeRect({bounds_.x - 2.0f, bounds_.y - 2.0f,
                             bounds_.width + 4.0f, bounds_.height + 4.0f},
                            tokens.ring, 1.5f, 4.0f);
    }
}

std::string StepSequencer::GetDebugText() const {
    return "StepSequencer " + std::to_string(rows_) + "x" + std::to_string(steps_);
}

} // namespace XER::UI::Widgets
