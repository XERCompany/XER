#include "arrangement_timeline.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kHeaderWidth = 96.0f;
constexpr float kMinTrackHeight = 36.0f;
constexpr float kEdgeWidth = 6.0f;
} // namespace

ArrangementTimeline::ArrangementTimeline() = default;

std::shared_ptr<ArrangementTimeline> ArrangementTimeline::Create() {
    return std::shared_ptr<ArrangementTimeline>(new ArrangementTimeline());
}

void ArrangementTimeline::SetTrackCount(int tracks) {
    track_count_ = std::max(1, tracks);
    track_names_.resize(track_count_);
    Invalidate();
}

void ArrangementTimeline::SetTrackName(int track, std::string name) {
    if (track < 0 || track >= track_count_) return;
    if (static_cast<int>(track_names_.size()) < track_count_) {
        track_names_.resize(track_count_);
    }
    track_names_[track] = std::move(name);
    Invalidate();
}

void ArrangementTimeline::SetClips(std::vector<Clip> clips) {
    clips_ = std::move(clips);
    Invalidate();
}

void ArrangementTimeline::SetOnClipsChanged(
    std::function<void(const std::vector<Clip>&)> callback) {
    on_clips_changed_ = std::move(callback);
}

void ArrangementTimeline::SetVisibleBeats(float beats) {
    visible_beats_ = std::clamp(beats, 1.0f, 512.0f);
    Invalidate();
}

void ArrangementTimeline::SetScrollBeat(float beat) {
    scroll_beat_ = std::max(0.0f, beat);
    Invalidate();
}

void ArrangementTimeline::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size ArrangementTimeline::GetMinSize() const { return {240.0f, 120.0f}; }
Layout::Size ArrangementTimeline::GetPreferredSize() const { return {720.0f, 300.0f}; }
Layout::Size ArrangementTimeline::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void ArrangementTimeline::Tick(double) {}

Layout::Rect ArrangementTimeline::LaneRect() const {
    const auto b = GetBounds();
    return {b.x + kHeaderWidth, b.y, b.width - kHeaderWidth, b.height};
}

float ArrangementTimeline::TrackHeight() const {
    const auto lanes = LaneRect();
    return std::max(kMinTrackHeight,
                    lanes.height / static_cast<float>(track_count_));
}

float ArrangementTimeline::BeatAtX(float x) const {
    const auto lanes = LaneRect();
    if (lanes.width <= 0.0f) return 0.0f;
    return scroll_beat_ + (x - lanes.x) / lanes.width * visible_beats_;
}

float ArrangementTimeline::XAtBeat(float beat) const {
    const auto lanes = LaneRect();
    return lanes.x + (beat - scroll_beat_) / visible_beats_ * lanes.width;
}

int ArrangementTimeline::ClipAt(Layout::Point point, int* edge) const {
    const float th = TrackHeight();
    const auto lanes = LaneRect();
    if (edge) *edge = 0;
    for (int i = static_cast<int>(clips_.size()) - 1; i >= 0; --i) {
        const Clip& c = clips_[i];
        if (c.track < 0 || c.track >= track_count_) continue;
        const float x0 = XAtBeat(c.start);
        const float x1 = XAtBeat(c.start + c.length);
        const float y = lanes.y + c.track * th;
        const Layout::Rect r{x0, y + 2.0f, x1 - x0, th - 4.0f};
        if (r.Contains(point)) {
            if (edge) {
                // Fade grips live in the top corners (Ardour's object-
                // mode grips); the trim edges stay in the body band
                // below them so the two never fight.
                const bool top_strip = point.y < y + 2.0f + 10.0f;
                if (point.x < x0 + kEdgeWidth) {
                    *edge = top_strip ? -2 : -1;
                } else if (point.x > x1 - kEdgeWidth) {
                    *edge = top_strip ? 2 : 1;
                }
            }
            return i;
        }
    }
    return -1;
}

void ArrangementTimeline::NotifyChanged() {
    Invalidate();
    if (on_clips_changed_) on_clips_changed_(clips_);
}

bool ArrangementTimeline::HandleEvent(const Event& event) {
    const auto lanes = LaneRect();
    switch (event.type) {
    case Event::Type::MouseDown: {
        if (!lanes.Contains(event.position)) return false;
        int edge = 0;
        const int hit = ClipAt(event.position, &edge);
        if (hit < 0) return false;
        drag_index_ = hit;
        drag_edge_ = edge;
        drag_grab_offset_ = BeatAtX(event.position.x) - clips_[hit].start;
        return true;
    }
    case Event::Type::MouseMove: {
        if (drag_index_ < 0 || drag_index_ >= static_cast<int>(clips_.size())) {
            return false;
        }
        Clip& c = clips_[drag_index_];
        const float beat = BeatAtX(event.position.x);
        if (drag_edge_ == -2) {
            // Fade-in length: how far the grip has been pulled inward.
            c.fade_in = std::clamp(beat - c.start, 0.0f, c.length);
        } else if (drag_edge_ == 2) {
            c.fade_out = std::clamp(c.start + c.length - beat, 0.0f,
                                    c.length);
        } else if (drag_edge_ == 0) {
            // Body drag: time only. Vertical lane changes are a
            // deliberate mode in real DAWs, not an accident of sloppy
            // horizontal dragging.
            c.start = std::max(0.0f, beat - drag_grab_offset_);
        } else if (drag_edge_ < 0) {
            // Left trim: the end stays pinned.
            const float end = c.start + c.length;
            c.start = std::clamp(beat, 0.0f, end - 0.25f);
            c.length = end - c.start;
        } else {
            c.length = std::max(0.25f, beat - c.start);
        }
        NotifyChanged();
        return true;
    }
    case Event::Type::MouseUp: {
        if (drag_index_ >= 0) {
            drag_index_ = -1;
            return true;
        }
        return false;
    }
    case Event::Type::MouseWheel: {
        if (!lanes.Contains(event.position)) return false;
        // Zoom anchored at the cursor: the beat under the mouse stays
        // under the mouse, which is what makes wheel-zoom feel like
        // a magnifying glass instead of the view jumping.
        const float anchor_beat = BeatAtX(event.position.x);
        const float factor = event.wheel_delta > 0 ? 0.8f : 1.25f;
        SetVisibleBeats(visible_beats_ * factor);
        const auto lanes_now = LaneRect();
        const float frac = (event.position.x - lanes_now.x) / lanes_now.width;
        SetScrollBeat(anchor_beat - frac * visible_beats_);
        return true;
    }
    default:
        return false;
    }
}

void ArrangementTimeline::Render(Rendering::Renderer& renderer,
                                 const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;
    const auto lanes = LaneRect();
    const float th = TrackHeight();

    renderer.FillRect(b, tokens.surface, tokens.radius_medium);
    renderer.PushClip(b);

    // Track lanes with alternating shading.
    for (int t = 0; t < track_count_; ++t) {
        const float y = lanes.y + t * th;
        if (y > lanes.y + lanes.height) break;
        if (t % 2 == 1) {
            Theme::Color shade = tokens.background;
            shade.a *= 0.4f;
            renderer.FillRect({lanes.x, y, lanes.width, th}, shade, 0.0f);
        }
        Theme::Color sep = tokens.border;
        sep.a *= 0.5f;
        renderer.DrawLine({b.x, y}, {b.x + b.width, y}, sep, 1.0f);
    }

    // Beat ruler lines: bars strong, beats light.
    const int first_beat = static_cast<int>(scroll_beat_);
    const int last_beat = static_cast<int>(scroll_beat_ + visible_beats_) + 1;
    for (int beat = first_beat; beat <= last_beat; ++beat) {
        const float x = XAtBeat(static_cast<float>(beat));
        if (x < lanes.x || x > lanes.x + lanes.width) continue;
        const bool is_bar = (beat % 4) == 0;
        Theme::Color lc = tokens.border;
        lc.a *= is_bar ? 0.9f : 0.3f;
        renderer.DrawLine({x, lanes.y}, {x, lanes.y + lanes.height}, lc, 1.0f);
    }

    // Clips.
    for (int i = 0; i < static_cast<int>(clips_.size()); ++i) {
        const Clip& c = clips_[i];
        if (c.track < 0 || c.track >= track_count_) continue;
        const float x0 = XAtBeat(c.start);
        const float x1 = XAtBeat(c.start + c.length);
        if (x1 < lanes.x || x0 > lanes.x + lanes.width) continue;
        const float y = lanes.y + c.track * th;
        const Layout::Rect r{x0, y + 2.0f, x1 - x0, th - 4.0f};

        // Clip color from its hue identity, saturation pulled back so
        // labels stay readable — the Ableton/Logic pastel-clip look.
        const float hue = c.hue - std::floor(c.hue);
        auto hsv = [](float h, float s, float v) {
            auto channel = [h, s, v](int n) -> float {
                const float k = std::fmod(static_cast<float>(n) + h * 6.0f, 6.0f);
                return v - v * s * std::max(0.0f, std::min({k, 4.0f - k, 1.0f}));
            };
            return Theme::Color{channel(5), channel(3), channel(1), 1.0f};
        };
        Theme::Color fill = hsv(hue, 0.45f, 0.75f);
        renderer.FillRect(r, fill, 3.0f);

        // Fade triangles: the slope line every DAW draws from the top
        // corner down to where the fade completes. The darkened wedge
        // reads as the silent part of the clip.
        const float px_per_beat =
            lanes.width / std::max(visible_beats_, 0.001f);
        if (c.fade_in > 0.001f) {
            const float fw = std::min(c.fade_in * px_per_beat, r.width);
            renderer.DrawLine({r.x, r.y}, {r.x + fw, r.y + r.height * 0.55f},
                              {0.05f, 0.05f, 0.08f, 0.85f}, 1.2f);
        }
        if (c.fade_out > 0.001f) {
            const float fw = std::min(c.fade_out * px_per_beat, r.width);
            renderer.DrawLine({r.x + r.width, r.y},
                              {r.x + r.width - fw, r.y + r.height * 0.55f},
                              {0.05f, 0.05f, 0.08f, 0.85f}, 1.2f);
        }
        if (i == drag_index_) {
            renderer.StrokeRect(r, tokens.foreground, 1.5f, 3.0f);
        }
        // Clip label in the top-left, the DAW convention.
        if (!c.label.empty() && r.width > 24.0f) {
            Rendering::TextStyle style;
            style.size = 10.0f;
            style.weight = 500;
            style.color = {0.05f, 0.05f, 0.08f, 1.0f};
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
            renderer.PushClip(r);
            renderer.DrawText(c.label, {r.x + 4.0f, r.y + 2.0f, r.width - 8.0f, 12.0f}, style);
            renderer.PopClip();
        }
    }

    // Playhead across all lanes.
    if (playhead_beat_ >= 0.0f) {
        const float px = XAtBeat(playhead_beat_);
        if (px >= lanes.x && px <= lanes.x + lanes.width) {
            renderer.DrawLine({px, lanes.y}, {px, lanes.y + lanes.height},
                              tokens.accent, 1.5f);
        }
    }

    // Track headers.
    renderer.FillRect({b.x, b.y, kHeaderWidth, b.height}, tokens.background, 0.0f);
    for (int t = 0; t < track_count_; ++t) {
        const float y = lanes.y + t * th;
        if (y > lanes.y + lanes.height) break;
        Rendering::TextStyle style;
        style.size = 11.0f;
        style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
        const std::string name =
            (t < static_cast<int>(track_names_.size()) && !track_names_[t].empty())
                ? track_names_[t]
                : "Track " + std::to_string(t + 1);
        renderer.DrawText(name, {b.x + 8.0f, y + th * 0.5f - 7.0f,
                                 kHeaderWidth - 16.0f, 14.0f}, style);
    }
    renderer.DrawLine({b.x + kHeaderWidth, b.y}, {b.x + kHeaderWidth, b.y + b.height},
                      tokens.border, 1.0f);

    renderer.PopClip();
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);
}

} // namespace XER::UI::Widgets
