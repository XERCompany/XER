#include "mixer_strip.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kMinDb = -60.0f;
constexpr float kMaxDb = 12.0f;
constexpr float kLabelHeight = 20.0f;
constexpr float kButtonHeight = 18.0f;
constexpr float kPanHeight = 44.0f;
constexpr float kPad = 6.0f;
constexpr float kMeterWidth = 5.0f;
} // namespace

MixerStrip::MixerStrip() {
    SetFocusable(true);
}

std::shared_ptr<MixerStrip> MixerStrip::Create() {
    return std::shared_ptr<MixerStrip>(new MixerStrip());
}

void MixerStrip::SetLabel(std::string label) {
    label_ = std::move(label);
    Invalidate();
}

void MixerStrip::SetGainDb(float db) {
    const float clamped = std::clamp(db, kMinDb, kMaxDb);
    if (clamped == gain_db_) return;
    gain_db_ = clamped;
    Invalidate();
}

void MixerStrip::SetOnGainChanged(std::function<void(float)> callback) {
    on_gain_changed_ = std::move(callback);
}

void MixerStrip::SetPan(float pan) {
    pan_ = std::clamp(pan, -1.0f, 1.0f);
    Invalidate();
}

void MixerStrip::SetOnPanChanged(std::function<void(float)> callback) {
    on_pan_changed_ = std::move(callback);
}

void MixerStrip::SetMuted(bool muted) {
    if (muted == muted_) return;
    muted_ = muted;
    Invalidate();
}

void MixerStrip::SetSoloed(bool soloed) {
    if (soloed == soloed_) return;
    soloed_ = soloed;
    Invalidate();
}

void MixerStrip::SetOnMuteChanged(std::function<void(bool)> callback) {
    on_mute_changed_ = std::move(callback);
}

void MixerStrip::SetOnSoloChanged(std::function<void(bool)> callback) {
    on_solo_changed_ = std::move(callback);
}

void MixerStrip::SetLevels(float left, float right) {
    level_l_ = std::clamp(left, 0.0f, 1.0f);
    level_r_ = std::clamp(right, 0.0f, 1.0f);
}

void MixerStrip::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size MixerStrip::GetMinSize() const { return {48.0f, 160.0f}; }
Layout::Size MixerStrip::GetPreferredSize() const { return {64.0f, 280.0f}; }
Layout::Size MixerStrip::GetMaxSize() const { return {120.0f, 100000.0f}; }

// Console fader law: the top half of the physical travel covers
// +12..0 dB and the bottom half covers 0..-60, so unity gain lands at
// the mid-throw detent a hand expects, and the resolution around
// 0 dB — where mixing actually happens — is finest.
float MixerStrip::GainToTravel(float db) const {
    if (db >= 0.0f) {
        return 0.5f + (db / kMaxDb) * 0.5f;
    }
    return 0.5f * (1.0f - db / kMinDb);
}

float MixerStrip::TravelToGain(float travel) const {
    travel = std::clamp(travel, 0.0f, 1.0f);
    if (travel >= 0.5f) {
        return (travel - 0.5f) * 2.0f * kMaxDb;
    }
    return kMinDb * (1.0f - travel * 2.0f);
}

Layout::Rect MixerStrip::FaderRect() const {
    const auto b = GetBounds();
    const float top = b.y + kPad + kPanHeight;
    const float bottom = b.y + b.height - kLabelHeight - kButtonHeight * 2.0f - kPad * 4.0f;
    return {b.x + kPad, top, b.width - kPad * 2.0f - kMeterWidth * 2.0f - 6.0f,
            std::max(40.0f, bottom - top)};
}

Layout::Rect MixerStrip::PanRect() const {
    const auto b = GetBounds();
    const float size = std::min(b.width - kPad * 2.0f, kPanHeight - 8.0f);
    return {b.x + (b.width - size) * 0.5f, b.y + kPad, size, size};
}

void MixerStrip::Tick(double dt_seconds) {
    // Meter ballistics: fast attack, slow release — the same one-pole
    // pair the level meter widget uses, because unsmoothed peaks are
    // unreadable at display rate.
    const float dt = static_cast<float>(dt_seconds);
    auto smooth = [dt](float s, float target) {
        const float tau = target > s ? 0.02f : 0.25f;
        return s + (target - s) * (1.0f - std::exp(-dt / tau));
    };
    const float nl = smooth(smooth_l_, level_l_);
    const float nr = smooth(smooth_r_, level_r_);
    if (std::abs(nl - smooth_l_) > 1e-4f || std::abs(nr - smooth_r_) > 1e-4f) {
        smooth_l_ = nl;
        smooth_r_ = nr;
        Invalidate();
    }
}

bool MixerStrip::HandleEvent(const Event& event) {
    const auto b = GetBounds();
    const auto fader = FaderRect();
    const auto pan_rect = PanRect();
    const float buttons_y = b.y + b.height - kLabelHeight - kButtonHeight * 2.0f - kPad * 2.0f;
    const Layout::Rect mute_rect{b.x + kPad, buttons_y, b.width - kPad * 2.0f, kButtonHeight};
    const Layout::Rect solo_rect{b.x + kPad, buttons_y + kButtonHeight + kPad * 0.5f,
                                 b.width - kPad * 2.0f, kButtonHeight};

    switch (event.type) {
    case Event::Type::MouseDown: {
        if (mute_rect.Contains(event.position)) {
            SetMuted(!muted_);
            if (on_mute_changed_) on_mute_changed_(muted_);
            return true;
        }
        if (solo_rect.Contains(event.position)) {
            SetSoloed(!soloed_);
            if (on_solo_changed_) on_solo_changed_(soloed_);
            return true;
        }
        if (pan_rect.Contains(event.position)) {
            drag_ = DragTarget::kPan;
            const float center = pan_rect.x + pan_rect.width * 0.5f;
            SetPan((event.position.x - center) / (pan_rect.width * 0.5f));
            if (on_pan_changed_) on_pan_changed_(pan_);
            return true;
        }
        if (fader.Contains(event.position)) {
            drag_ = DragTarget::kFader;
            const float travel = 1.0f - (event.position.y - fader.y) / fader.height;
            SetGainDb(TravelToGain(travel));
            if (on_gain_changed_) on_gain_changed_(gain_db_);
            return true;
        }
        return false;
    }
    case Event::Type::MouseMove: {
        if (drag_ == DragTarget::kFader) {
            const float travel = 1.0f - (event.position.y - fader.y) / fader.height;
            SetGainDb(TravelToGain(travel));
            if (on_gain_changed_) on_gain_changed_(gain_db_);
            return true;
        }
        if (drag_ == DragTarget::kPan) {
            const float center = pan_rect.x + pan_rect.width * 0.5f;
            SetPan((event.position.x - center) / (pan_rect.width * 0.5f));
            if (on_pan_changed_) on_pan_changed_(pan_);
            return true;
        }
        return false;
    }
    case Event::Type::MouseUp: {
        if (drag_ != DragTarget::kNone) {
            drag_ = DragTarget::kNone;
            return true;
        }
        return false;
    }
    case Event::Type::KeyDown: {
        // WAI-APG slider keys on the fader.
        const float step = 1.0f;
        if (event.key == KeyCode::ArrowUp) {
            SetGainDb(gain_db_ + step);
        } else if (event.key == KeyCode::ArrowDown) {
            SetGainDb(gain_db_ - step);
        } else if (event.key == KeyCode::Home) {
            SetGainDb(kMaxDb);
        } else if (event.key == KeyCode::End) {
            SetGainDb(kMinDb);
        } else {
            return false;
        }
        if (on_gain_changed_) on_gain_changed_(gain_db_);
        return true;
    }
    default:
        return false;
    }
}

void MixerStrip::Render(Rendering::Renderer& renderer,
                        const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;

    renderer.FillRect(b, tokens.surface, tokens.radius_medium);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);

    // Pan knob: a small rotary with a center detent line.
    const auto pan_rect = PanRect();
    renderer.FillRect(pan_rect, tokens.input, pan_rect.width * 0.5f);
    renderer.StrokeRect(pan_rect, tokens.border, 1.0f, pan_rect.width * 0.5f);
    const float cx = pan_rect.x + pan_rect.width * 0.5f;
    const float cy = pan_rect.y + pan_rect.height * 0.5f;
    // -135..+135 degree sweep like a console pan pot.
    const float angle = (-135.0f + (pan_ + 1.0f) * 135.0f) * 3.14159265f / 180.0f;
    const Layout::Point tip{cx + std::sin(angle) * pan_rect.width * 0.38f,
                            cy - std::cos(angle) * pan_rect.width * 0.38f};
    renderer.DrawLine({cx, cy}, tip, tokens.accent, 2.0f);

    // Fader track.
    const auto fader = FaderRect();
    const float track_x = fader.x + fader.width * 0.5f;
    renderer.DrawLine({track_x, fader.y}, {track_x, fader.y + fader.height},
                      tokens.border, 2.0f);
    // Unity-gain detent mark at 50% travel.
    const float unity_y = fader.y + fader.height * 0.5f;
    renderer.DrawLine({fader.x, unity_y}, {fader.x + fader.width, unity_y},
                      tokens.muted, 1.0f);

    // Fader cap.
    const float travel = GainToTravel(gain_db_);
    const float cap_y = fader.y + (1.0f - travel) * fader.height;
    const Layout::Rect cap{fader.x, cap_y - 5.0f, fader.width, 10.0f};
    renderer.FillRect(cap, tokens.secondary, 2.0f);
    renderer.StrokeRect(cap, tokens.border, 1.0f, 2.0f);
    renderer.DrawLine({cap.x + 2.0f, cap_y}, {cap.x + cap.width - 2.0f, cap_y},
                      tokens.accent, 1.5f);

    // Meters beside the fader: green body, amber top, red peak zone.
    const float meter_x = fader.x + fader.width + 6.0f;
    const float meter_h = fader.height;
    auto draw_meter = [&](float x, float level) {
        renderer.FillRect({x, fader.y, kMeterWidth, meter_h}, tokens.input, 1.0f);
        const float fill_h = meter_h * level;
        Theme::Color green{0.25f, 0.8f, 0.3f, 1.0f};
        Theme::Color amber{0.95f, 0.7f, 0.1f, 1.0f};
        const float y0 = fader.y + meter_h - fill_h;
        renderer.FillRect({x, y0, kMeterWidth, fill_h}, green, 0.0f);
        if (level > 0.8f) {
            const float ah = meter_h * std::min(level - 0.8f, 0.15f);
            renderer.FillRect({x, fader.y + meter_h * 0.05f, kMeterWidth, ah}, amber, 0.0f);
        }
    };
    draw_meter(meter_x, muted_ ? 0.0f : smooth_l_);
    draw_meter(meter_x + kMeterWidth + 2.0f, muted_ ? 0.0f : smooth_r_);

    // Mute/solo buttons — console colors: mute amber/red lit, solo
    // green. Lit state fills, unlit is a ghost outline.
    const float buttons_y = b.y + b.height - kLabelHeight - kButtonHeight * 2.0f - kPad * 2.0f;
    const Layout::Rect mute_rect{b.x + kPad, buttons_y, b.width - kPad * 2.0f, kButtonHeight};
    const Layout::Rect solo_rect{b.x + kPad, buttons_y + kButtonHeight + kPad * 0.5f,
                                 b.width - kPad * 2.0f, kButtonHeight};
    Rendering::TextStyle btn_style;
    btn_style.size = 10.0f;
    btn_style.weight = 600;

    if (muted_) {
        Theme::Color mc{0.9f, 0.35f, 0.15f, 1.0f};
        renderer.FillRect(mute_rect, mc, 3.0f);
        btn_style.color = tokens.accent_foreground;
    } else {
        renderer.StrokeRect(mute_rect, tokens.border, 1.0f, 3.0f);
        btn_style.color = tokens.muted;
    }
    renderer.DrawText("M", {mute_rect.x + mute_rect.width * 0.5f - 4.0f,
                            mute_rect.y + 3.0f, 12.0f, 12.0f}, btn_style);

    if (soloed_) {
        Theme::Color sc{0.2f, 0.7f, 0.3f, 1.0f};
        renderer.FillRect(solo_rect, sc, 3.0f);
        btn_style.color = tokens.accent_foreground;
    } else {
        renderer.StrokeRect(solo_rect, tokens.border, 1.0f, 3.0f);
        btn_style.color = tokens.muted;
    }
    renderer.DrawText("S", {solo_rect.x + solo_rect.width * 0.5f - 4.0f,
                            solo_rect.y + 3.0f, 12.0f, 12.0f}, btn_style);

    // Channel label strip at the bottom, scribble-strip style.
    Rendering::TextStyle label_style;
    label_style.size = 10.0f;
    label_style.color = tokens.foreground;
    renderer.DrawText(label_, {b.x + kPad, b.y + b.height - kLabelHeight,
                               b.width - kPad * 2.0f, kLabelHeight - 4.0f},
                      label_style);
}

} // namespace XER::UI::Widgets
