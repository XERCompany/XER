#include "envelope_editor.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPadding = 10.0f;
constexpr float kPointRadius = 5.0f;
constexpr float kHitRadius = 9.0f;
constexpr auto kDoubleClickWindow = std::chrono::milliseconds(450);
constexpr float kDoubleClickRadius = 10.0f;
constexpr double kCommitIdleSeconds = 0.3;
} // namespace

EnvelopeEditor::EnvelopeEditor() {
    SetFocusable(true);
    // A sensible default: a simple attack-decay shape.
    points_ = {{0.0f, 0.0f}, {0.15f, 1.0f}, {0.6f, 0.4f}, {1.0f, 0.0f}};
    curves_.assign(points_.size() - 1, 0.0f);
}

std::shared_ptr<EnvelopeEditor> EnvelopeEditor::Create() {
    return std::shared_ptr<EnvelopeEditor>(new EnvelopeEditor());
}

void EnvelopeEditor::SetPoints(const std::vector<Point>& points) {
    if (points.size() < 2) {
        return;
    }
    points_ = points;
    SortAndClamp();
    curves_.assign(points_.size() - 1, 0.0f);
    Invalidate();
}

void EnvelopeEditor::SetCurve(size_t segment, float curve) {
    if (segment >= curves_.size()) {
        return;
    }
    curves_[segment] = std::clamp(curve, -1.0f, 1.0f);
    Invalidate();
}

float EnvelopeEditor::GetCurve(size_t segment) const {
    return segment < curves_.size() ? curves_[segment] : 0.0f;
}

void EnvelopeEditor::LoadAdsr(float attack, float decay, float sustain, float release) {
    // Normalize the three time spans into the unit span; sustain is a
    // level. Times are relative, summing to the visible span.
    const float total = std::max(0.001f, attack + decay + release + 0.3f);
    const float a = attack / total;
    const float d = decay / total;
    const float s_end = 1.0f - release / total;
    points_ = {
        {0.0f, 0.0f},
        {a, 1.0f},
        {a + d, sustain},
        {s_end, sustain},
        {1.0f, 0.0f},
    };
    curves_.assign(points_.size() - 1, 0.0f);
    // Classic analog envelopes curve their attack concave-down and the
    // decay/release exponential — a default that reads correctly.
    curves_[0] = 0.3f;
    if (curves_.size() > 1) curves_[1] = -0.5f;
    if (curves_.size() > 3) curves_[3] = -0.5f;
    Invalidate();
}

float EnvelopeEditor::Evaluate(float time) const {
    if (points_.empty()) return 0.0f;
    if (time <= points_.front().time) return points_.front().level;
    if (time >= points_.back().time) return points_.back().level;
    for (size_t i = 0; i + 1 < points_.size(); ++i) {
        const Point& a = points_[i];
        const Point& b = points_[i + 1];
        if (time < a.time || time > b.time) {
            continue;
        }
        const float span = std::max(1e-6f, b.time - a.time);
        float t = (time - a.time) / span;
        const float curve = i < curves_.size() ? curves_[i] : 0.0f;
        // Curvature warps the interpolation parameter: positive curve
        // stays low then rushes (logarithmic attack), negative rushes
        // early then settles (exponential). Symmetric power warp.
        if (std::fabs(curve) > 1e-4f) {
            const float k = 1.0f + std::fabs(curve) * 4.0f;
            t = curve > 0.0f ? std::pow(t, k) : 1.0f - std::pow(1.0f - t, k);
        }
        return a.level + (b.level - a.level) * t;
    }
    return points_.back().level;
}

void EnvelopeEditor::SetOnShapeChange(std::function<void()> callback) {
    on_change_ = std::move(callback);
}
void EnvelopeEditor::SetOnShapeCommitted(std::function<void()> callback) {
    on_commit_ = std::move(callback);
}

void EnvelopeEditor::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size EnvelopeEditor::GetMinSize() const { return {100.0f, 60.0f}; }
Layout::Size EnvelopeEditor::GetPreferredSize() const { return {220.0f, 120.0f}; }
Layout::Size EnvelopeEditor::GetMaxSize() const { return {100000.0f, 100000.0f}; }

Layout::Rect EnvelopeEditor::Inner() const {
    return {bounds_.x + kPadding, bounds_.y + kPadding,
            std::max(1.0f, bounds_.width - 2.0f * kPadding),
            std::max(1.0f, bounds_.height - 2.0f * kPadding)};
}

Layout::Point EnvelopeEditor::ToPixels(const Point& p) const {
    const auto inner = Inner();
    return {inner.x + p.time * inner.width,
            inner.y + (1.0f - p.level) * inner.height};
}

EnvelopeEditor::Point EnvelopeEditor::FromPixels(const Layout::Point& pos) const {
    const auto inner = Inner();
    return {std::clamp((pos.x - inner.x) / inner.width, 0.0f, 1.0f),
            std::clamp(1.0f - (pos.y - inner.y) / inner.height, 0.0f, 1.0f)};
}

int EnvelopeEditor::HitPoint(const Layout::Point& pos) const {
    for (size_t i = 0; i < points_.size(); ++i) {
        const auto px = ToPixels(points_[i]);
        if (std::hypot(pos.x - px.x, pos.y - px.y) <= kHitRadius) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void EnvelopeEditor::SortAndClamp() {
    for (auto& p : points_) {
        p.time = std::clamp(p.time, 0.0f, 1.0f);
        p.level = std::clamp(p.level, 0.0f, 1.0f);
    }
    std::sort(points_.begin(), points_.end(),
              [](const Point& a, const Point& b) { return a.time < b.time; });
}

void EnvelopeEditor::FireChange() {
    pending_commit_ = true;
    commit_idle_ = 0.0;
    if (on_change_) {
        on_change_();
    }
    Invalidate();
}

void EnvelopeEditor::Commit() {
    if (!pending_commit_) {
        return;
    }
    pending_commit_ = false;
    if (on_commit_) {
        on_commit_();
    }
}

void EnvelopeEditor::Tick(double dt_seconds) {
    if (pending_commit_ && drag_point_ < 0 && drag_segment_ < 0) {
        commit_idle_ += dt_seconds;
        if (commit_idle_ >= kCommitIdleSeconds) {
            Commit();
        }
    }
}

bool EnvelopeEditor::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::Blur) {
        drag_point_ = -1;
        drag_segment_ = -1;
        Commit();
        return false;
    }

    switch (event.type) {
    case Event::Type::MouseDown: {
        if (event.mouse_button != MouseButton::Left) {
            return false;
        }
        const int hit = HitPoint(event.position);
        if (hit >= 0) {
            drag_point_ = hit;
            return true;
        }
        if (event.is_shift) {
            // Shift+drag vertically on a segment bends its curvature.
            const auto pos = FromPixels(event.position);
            for (size_t i = 0; i + 1 < points_.size(); ++i) {
                if (pos.time >= points_[i].time && pos.time <= points_[i + 1].time) {
                    drag_segment_ = static_cast<int>(i);
                    return true;
                }
            }
        }
        return false;
    }

    case Event::Type::MouseMove: {
        if (drag_point_ >= 0 && event.mouse_button == MouseButton::Left) {
            auto pos = FromPixels(event.position);
            // Endpoints move vertically only — the span ends are fixed.
            const bool is_first = drag_point_ == 0;
            const bool is_last = drag_point_ == static_cast<int>(points_.size()) - 1;
            if (!is_first && !is_last) {
                // Clamp between neighbors — the curve never folds back.
                const float lo = points_[drag_point_ - 1].time + 0.005f;
                const float hi = points_[drag_point_ + 1].time - 0.005f;
                points_[drag_point_].time = std::clamp(pos.time, lo, hi);
            }
            points_[drag_point_].level = pos.level;
            FireChange();
            return true;
        }
        if (drag_segment_ >= 0 && event.mouse_button == MouseButton::Left) {
            // Vertical drag distance since segment grab maps to curve.
            const float delta = (Inner().y + Inner().height / 2.0f - event.position.y) /
                (Inner().height / 2.0f);
            SetCurve(static_cast<size_t>(drag_segment_),
                     std::clamp(delta, -1.0f, 1.0f));
            FireChange();
            return true;
        }
        return false;
    }

    case Event::Type::MouseUp:
        if (event.mouse_button != MouseButton::Left) {
            return false;
        }
        if (drag_point_ >= 0 || drag_segment_ >= 0) {
            drag_point_ = -1;
            drag_segment_ = -1;
            Commit();
            return true;
        }
        return false;

    case Event::Type::Click: {
        if (event.mouse_button != MouseButton::Left) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        const float dist = std::hypot(event.position.x - last_click_pos_.x,
                                      event.position.y - last_click_pos_.y);
        const bool double_click =
            now - last_click_ < kDoubleClickWindow && dist <= kDoubleClickRadius;
        last_click_ = now;
        last_click_pos_ = event.position;
        if (!double_click) {
            return true;
        }
        last_click_ = std::chrono::steady_clock::time_point{};
        const int hit = HitPoint(event.position);
        if (hit > 0 && hit < static_cast<int>(points_.size()) - 1) {
            // Double-click a middle point deletes it.
            points_.erase(points_.begin() + hit);
            curves_.assign(points_.size() - 1, 0.0f);
        } else if (hit < 0) {
            // Double-click empty space inserts a point.
            const auto pos = FromPixels(event.position);
            points_.push_back(pos);
            SortAndClamp();
            curves_.assign(points_.size() - 1, 0.0f);
        } else {
            return true;
        }
        FireChange();
        Commit();
        return true;
    }

    default:
        return false;
    }
}

void EnvelopeEditor::Render(Rendering::Renderer& renderer,
                            const Theme::Tokens& tokens) {
    const auto inner = Inner();
    if (inner.width <= 4.0f || inner.height <= 4.0f) {
        return;
    }
    const bool enabled = IsEnabled();
    const Theme::Color accent = enabled ? tokens.accent : tokens.muted;

    renderer.FillRect(inner, tokens.surface, 4.0f);
    renderer.StrokeRect(inner, tokens.border, 1.0f, 4.0f);

    // Grid: quarter divisions — envelope editing is a time/level
    // proportion game, the grid is the reference.
    Theme::Color grid = tokens.muted;
    grid.a *= 0.25f;
    for (int i = 1; i < 4; ++i) {
        const float gx = inner.x + inner.width * i / 4.0f;
        const float gy = inner.y + inner.height * i / 4.0f;
        renderer.DrawLine({gx, inner.y}, {gx, inner.y + inner.height}, grid, 0.5f);
        renderer.DrawLine({inner.x, gy}, {inner.x + inner.width, gy}, grid, 0.5f);
    }

    // The curve — evaluated densely so curved segments render as
    // actual curves, not chords.
    const int steps = std::max(32, static_cast<int>(inner.width / 2.0f));
    Layout::Point prev{};
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float level = Evaluate(t);
        const Layout::Point cur{
            inner.x + t * inner.width,
            inner.y + (1.0f - level) * inner.height};
        if (i > 0) {
            renderer.DrawLine(prev, cur, accent, 1.8f);
        }
        prev = cur;
    }

    // Fill under the curve — the envelope's magnitude reads stronger
    // with a body, as in every synth editor.
    // (Skipped: the renderer has no polygon fill; the line reads
    // clearly enough at this scale.)

    // Points.
    for (size_t i = 0; i < points_.size(); ++i) {
        const auto px = ToPixels(points_[i]);
        const float r = static_cast<int>(i) == drag_point_
            ? kPointRadius + 1.5f : kPointRadius;
        renderer.FillRect({px.x - r, px.y - r, r * 2.0f, r * 2.0f},
                          accent, r);
        renderer.StrokeRect({px.x - r - 1.0f, px.y - r - 1.0f,
                             (r + 1.0f) * 2.0f, (r + 1.0f) * 2.0f},
                            tokens.surface, 1.5f, r + 1.0f);
    }

    if (IsFocusRingVisible()) {
        renderer.StrokeRect({inner.x - 2.0f, inner.y - 2.0f,
                             inner.width + 4.0f, inner.height + 4.0f},
                            tokens.ring, 1.5f, 6.0f);
    }
}

std::string EnvelopeEditor::GetDebugText() const {
    return "EnvelopeEditor points=" + std::to_string(points_.size());
}

} // namespace XER::UI::Widgets
