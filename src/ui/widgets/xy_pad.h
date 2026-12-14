#ifndef XER_UI_WIDGETS_XY_PAD_H
#define XER_UI_WIDGETS_XY_PAD_H

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "motion/motion.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {

// XY pad — a two-dimensional control binding two parameters at once
// (audio-ui XY Pad model): the KAOSS-style surface for filter
// cutoff/resonance, reverb size/damping, pan/width, or any pair of
// continuous parameters that belong on one gesture. A diagonal drag
// moves both in a single motion — the entire point of the control.
//
// Values are normalized 0..1 on both axes; hosts map them onto real
// parameter ranges (frequently log frequency scales), keeping the
// widget unit-free. Interaction mirrors the project Knob conventions:
//   * Drag follows the pointer continuously on both axes.
//   * Shift during a drag = 4x slower, applied per-move.
//   * Wheel nudges X; Shift+wheel nudges Y.
//   * Arrows step X (left/right) and Y (up/down); Shift = fine step,
//     PageUp/Down = large step on Y, Home/End = X extremes.
//   * Double-click or Delete/Backspace resets to the reset point.
// Callback split: OnValueChange live during gestures, OnValueCommitted
// once per gesture end (never for programmatic SetValue).
class XyPad final : public Widget {
public:
    static std::shared_ptr<XyPad> Create();

    // ---- value ----
    void SetValue(float x, float y);
    float GetX() const { return x_; }
    float GetY() const { return y_; }

    // ---- steps (normalized fractions of the axis range) ----
    void SetStep(float normalized_step);
    void SetFineStep(float normalized_step);
    void SetLargeStep(float normalized_step);

    // ---- reset ----
    // Double-click or Delete/Backspace restores this point.
    // Default is the center (0.5, 0.5).
    void SetResetPoint(float x, float y);
    void ClearResetPoint();
    bool HasResetPoint() const { return reset_x_.has_value(); }

    // ---- display ----
    // Crosshair guide lines through the current value (default on).
    void SetShowGuides(bool show);
    bool GetShowGuides() const { return show_guides_; }
    void SetCaption(std::string caption);
    const std::string& GetCaption() const { return caption_; }
    // Axis captions drawn dimmed along the edges ("cutoff"/"reso").
    void SetAxisLabels(std::string x_label, std::string y_label);

    // ---- callbacks ----
    void SetOnValueChange(std::function<void(float, float)> callback);
    void SetOnValueCommitted(std::function<void(float, float)> callback);

    bool IsDragging() const { return dragging_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    XyPad();

    void ApplyGesture(float x, float y);
    void CommitGesture();
    void ResetValue();
    Layout::Rect PadInner() const;
    Layout::Point HandleCenter() const;

    float x_ = 0.5f;
    float y_ = 0.5f;
    float step_ = 0.05f;
    float fine_step_ = 0.005f;
    float large_step_ = 0.1f;
    std::optional<float> reset_x_;
    std::optional<float> reset_y_;
    bool show_guides_ = true;
    std::string caption_;
    std::string x_label_;
    std::string y_label_;
    std::function<void(float, float)> on_value_change_;
    std::function<void(float, float)> on_value_committed_;

    // --- drag state ---
    bool dragging_ = false;
    Layout::Point grab_offset_{};  // pointer-to-handle delta at grab

    // --- commit debounce ---
    bool pending_commit_ = false;
    double commit_idle_ = 0.0;

    // --- double-click ---
    std::chrono::steady_clock::time_point last_click_{};
    Layout::Point last_click_pos_{};

    Layout::Rect bounds_{};
    Motion::Tween hover_glow_;
    bool was_focused_ = false;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_XY_PAD_H
