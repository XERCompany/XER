#ifndef XER_UI_WIDGETS_ENVELOPE_EDITOR_H
#define XER_UI_WIDGETS_ENVELOPE_EDITOR_H

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "motion/motion.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Envelope editor — a breakpoint ramp editor (audio-ui Envelope
// model): the ADSR-style shape control found on every synth and
// dynamics processor. Points are (time, level) pairs normalized to
// the editor's time span; segments can be linear or curved.
//
// Interaction:
//   * Drag a point to move it; horizontal movement is clamped between
//     its neighbors so the curve never folds backwards.
//   * Double-click empty space inserts a point; double-click a point
//     deletes it (first and last points are fixed endpoints).
//   * Shift+drag vertically on a segment bends its curvature
//     (exponential <-> linear <-> logarithmic, the "curve" knob of the
//     classic envelope generators).
// Callback split follows the project convention: live during the
// gesture, committed once at the end.
class EnvelopeEditor final : public Widget {
public:
    struct Point {
        float time = 0.0f;   // normalized 0..1 across the span
        float level = 0.0f;  // normalized 0..1, 1 at top
    };

    static std::shared_ptr<EnvelopeEditor> Create();

    // ---- shape ----
    void SetPoints(const std::vector<Point>& points);
    const std::vector<Point>& GetPoints() const { return points_; }
    // Segment curvature -1..1 (negative = exponential/fast attack,
    // positive = logarithmic/slow attack), per segment index.
    void SetCurve(size_t segment, float curve);
    float GetCurve(size_t segment) const;

    // ADSR convenience: load the classic four-stage shape.
    void LoadAdsr(float attack, float decay, float sustain, float release);

    // Evaluate the shape at normalized time — for visualizing what
    // the editor describes (and for tests).
    float Evaluate(float time) const;

    // ---- callbacks ----
    void SetOnShapeChange(std::function<void()> callback);
    void SetOnShapeCommitted(std::function<void()> callback);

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
    EnvelopeEditor();

    std::vector<Point> points_;
    std::vector<float> curves_;  // per-segment, size() == points_.size()-1

    int drag_point_ = -1;
    int drag_segment_ = -1;
    bool pending_commit_ = false;
    double commit_idle_ = 0.0;
    std::chrono::steady_clock::time_point last_click_{};
    Layout::Point last_click_pos_{};

    Layout::Rect bounds_{};
    std::function<void()> on_change_;
    std::function<void()> on_commit_;

    Layout::Rect Inner() const;
    Layout::Point ToPixels(const Point& p) const;
    Point FromPixels(const Layout::Point& pos) const;
    int HitPoint(const Layout::Point& pos) const;
    void FireChange();
    void Commit();
    void SortAndClamp();
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_ENVELOPE_EDITOR_H
