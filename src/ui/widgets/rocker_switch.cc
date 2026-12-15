#include "rocker_switch.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

RockerSwitch::RockerSwitch() {
    SetFocusable(true);
}

std::shared_ptr<RockerSwitch> RockerSwitch::Create() {
    return std::shared_ptr<RockerSwitch>(new RockerSwitch());
}

void RockerSwitch::SetOn(bool on) {
    if (on == on_) return;
    on_ = on;
    Invalidate();
}

void RockerSwitch::SetOnChanged(std::function<void(bool)> callback) {
    on_changed_ = std::move(callback);
}

void RockerSwitch::SetCaption(std::string caption) {
    caption_ = std::move(caption);
    Invalidate();
}

void RockerSwitch::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size RockerSwitch::GetMinSize() const { return {28.0f, 44.0f}; }
Layout::Size RockerSwitch::GetPreferredSize() const { return {36.0f, 60.0f}; }
Layout::Size RockerSwitch::GetMaxSize() const { return {80.0f, 140.0f}; }

void RockerSwitch::Tick(double dt_seconds) {
    // Critically-damped-ish snap toward the state — hardware rockers
    // don't glide, they click over the center dead zone.
    const float target = on_ ? 1.0f : -1.0f;
    const float diff = target - tilt_;
    if (std::abs(diff) < 0.002f) {
        if (tilt_ != target) {
            tilt_ = target;
            Invalidate();
        }
        return;
    }
    tilt_ += diff * std::min(1.0f, static_cast<float>(dt_seconds) * 22.0f);
    Invalidate();
}

bool RockerSwitch::HandleEvent(const Event& event) {
    switch (event.type) {
    case Event::Type::Click:
        if (!GetBounds().Contains(event.position)) return false;
        SetOn(!on_);
        if (on_changed_) on_changed_(on_);
        return true;
    case Event::Type::KeyDown:
        if (event.key == KeyCode::Space || event.key == KeyCode::Enter) {
            SetOn(!on_);
            if (on_changed_) on_changed_(on_);
            return true;
        }
        return false;
    default:
        return false;
    }
}

void RockerSwitch::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;

    const float caption_h = caption_.empty() ? 0.0f : 16.0f;
    const Layout::Rect frame{b.x, b.y, b.width, b.height - caption_h};

    // Recessed bezel — the switch sits in a mounting hole.
    renderer.FillRect(frame, tokens.input, tokens.radius_small);
    renderer.StrokeRect(frame, tokens.border, 1.0f, tokens.radius_small);

    // Actuator: the tilt shows as asymmetric shading — the pressed-in
    // side darkens and sinks, the released side catches the light.
    const Layout::Rect act{frame.x + 3.0f, frame.y + 3.0f,
                           frame.width - 6.0f, frame.height - 6.0f};
    renderer.FillRect(act, tokens.secondary, 2.0f);

    const float t = (tilt_ + 1.0f) * 0.5f;  // 0 off .. 1 on
    const float half_h = act.height * 0.5f;
    // ON half (top): shaded by how far it's pressed in.
    Theme::Color press_shade{0.0f, 0.0f, 0.0f, 0.35f};
    Theme::Color light_shade{1.0f, 1.0f, 1.0f, 0.18f};
    renderer.FillRect({act.x, act.y, act.width, half_h},
                      t > 0.5f ? press_shade : light_shade, 2.0f);
    renderer.FillRect({act.x, act.y + half_h, act.width, half_h},
                      t > 0.5f ? light_shade : press_shade, 2.0f);
    // Center parting line.
    renderer.DrawLine({act.x, act.y + half_h}, {act.x + act.width, act.y + half_h},
                      tokens.border, 1.0f);
    renderer.StrokeRect(act, tokens.border, 1.0f, 2.0f);

    // IEC 60417 symbols: I (line) at the top for ON, O (circle) at the
    // bottom for OFF — drawn, since the glyphs aren't in every font.
    const float cx = act.x + act.width * 0.5f;
    Theme::Color glyph = tokens.foreground;
    // I
    renderer.DrawLine({cx, act.y + half_h * 0.35f}, {cx, act.y + half_h * 0.75f},
                      glyph, 1.5f);
    // O
    const float ocy = act.y + half_h + half_h * 0.55f;
    const float radius = act.width * 0.16f;
    constexpr int kSegments = 12;
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = static_cast<float>(i) / kSegments * 6.2831853f;
        const float a1 = static_cast<float>(i + 1) / kSegments * 6.2831853f;
        renderer.DrawLine({cx + std::cos(a0) * radius, ocy + std::sin(a0) * radius},
                          {cx + std::cos(a1) * radius, ocy + std::sin(a1) * radius},
                          glyph, 1.5f);
    }

    // ON indicator LED beside the bezel top — hardware power switches
    // nearly always pair with a pilot light.
    if (on_) {
        Theme::Color pilot{0.95f, 0.25f, 0.15f, 1.0f};
        renderer.FillRect({frame.x + frame.width - 8.0f, frame.y + 4.0f, 4.0f, 4.0f},
                          pilot, 2.0f);
    }

    if (!caption_.empty()) {
        Rendering::TextStyle style;
        style.size = 9.0f;
        style.weight = 600;
        style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
        const auto measured = renderer.MeasureText(caption_, style);
        const float tx = b.x + std::max(0.0f, (b.width - measured.width) * 0.5f);
        renderer.DrawText(caption_,
                          {tx, frame.y + frame.height + 2.0f,
                           measured.width + 2.0f, measured.height + 2.0f},
                          style);
    }
}

} // namespace XER::UI::Widgets
