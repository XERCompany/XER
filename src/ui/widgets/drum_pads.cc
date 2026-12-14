#include "drum_pads.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kGap = 6.0f;
// Flash decay: fast enough that re-strikes read as separate hits,
// slow enough that a strike is visible at all (~150ms to dim).
constexpr float kFlashDecayTau = 0.06f;
} // namespace

DrumPads::DrumPads() {
    SetFocusable(true);
    Resize(rows_, cols_);
}

std::shared_ptr<DrumPads> DrumPads::Create() {
    return std::shared_ptr<DrumPads>(new DrumPads());
}

void DrumPads::Resize(int rows, int cols) {
    rows_ = std::clamp(rows, 1, 8);
    cols_ = std::clamp(cols, 1, 8);
    pads_.assign(static_cast<size_t>(rows_) * cols_, Pad{});
    Invalidate();
}

void DrumPads::SetPadLabel(int index, std::string label) {
    if (index < 0 || index >= static_cast<int>(pads_.size())) return;
    pads_[index].label = std::move(label);
    Invalidate();
}

void DrumPads::SetPadColor(int index, float r, float g, float b) {
    if (index < 0 || index >= static_cast<int>(pads_.size())) return;
    pads_[index].r = std::clamp(r, 0.0f, 1.0f);
    pads_[index].g = std::clamp(g, 0.0f, 1.0f);
    pads_[index].b = std::clamp(b, 0.0f, 1.0f);
    Invalidate();
}

void DrumPads::SetPadChokeGroup(int index, int group) {
    if (index < 0 || index >= static_cast<int>(pads_.size())) return;
    pads_[index].choke_group = group;
}

void DrumPads::SetPadNote(int index, int note) {
    if (index < 0 || index >= static_cast<int>(pads_.size())) return;
    pads_[index].note = std::clamp(note, 0, 127);
}

void DrumPads::FlashPad(int index, float intensity) {
    if (index < 0 || index >= static_cast<int>(pads_.size())) return;
    pads_[index].flash = std::clamp(intensity, 0.0f, 1.0f);
    Invalidate();
}

void DrumPads::SetOnPadStrike(std::function<void(int, float)> cb) {
    on_strike_ = std::move(cb);
}
void DrumPads::SetOnPadRelease(std::function<void(int)> cb) {
    on_release_ = std::move(cb);
}
void DrumPads::SetOnChoke(std::function<void(int)> cb) {
    on_choke_ = std::move(cb);
}

void DrumPads::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size DrumPads::GetMinSize() const { return {100.0f, 60.0f}; }
Layout::Size DrumPads::GetPreferredSize() const { return {280.0f, 160.0f}; }
Layout::Size DrumPads::GetMaxSize() const { return {100000.0f, 100000.0f}; }

Layout::Rect DrumPads::PadRect(int index) const {
    const int row = index / cols_;
    const int col = index % cols_;
    const float cell_w = (bounds_.width - kGap * (cols_ - 1)) / cols_;
    const float cell_h = (bounds_.height - kGap * (rows_ - 1)) / rows_;
    return {bounds_.x + col * (cell_w + kGap), bounds_.y + row * (cell_h + kGap),
            cell_w, cell_h};
}

int DrumPads::PadAt(const Layout::Point& pos) const {
    for (int i = 0; i < static_cast<int>(pads_.size()); ++i) {
        if (PadRect(i).Contains(pos)) {
            return i;
        }
    }
    return -1;
}

void DrumPads::Strike(int index, float velocity) {
    Pad& pad = pads_[index];
    pad.flash = 1.0f;
    pad.pressed = true;
    const int note = pad.note >= 0 ? pad.note : 36 + index;
    if (on_strike_) {
        on_strike_(note, std::clamp(velocity, 0.0f, 1.0f));
    }
    // Choke: striking silences the group-mates — the host performs the
    // actual voice cut; the widget reports the group once.
    if (pad.choke_group != 0 && on_choke_) {
        on_choke_(pad.choke_group);
    }
    Invalidate();
}

void DrumPads::Tick(double dt_seconds) {
    bool any = false;
    for (auto& pad : pads_) {
        if (pad.flash > 0.01f) {
            pad.flash *= std::exp(-static_cast<float>(dt_seconds) / kFlashDecayTau);
            any = true;
        }
    }
    if (any) {
        Invalidate();
    }
}

bool DrumPads::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::Blur) {
        mouse_pad_ = -1;
        for (auto& pad : pads_) pad.pressed = false;
        return false;
    }

    switch (event.type) {
    case Event::Type::MouseDown: {
        if (event.mouse_button != MouseButton::Left) return false;
        const int pad_index = PadAt(event.position);
        if (pad_index < 0) return false;
        mouse_pad_ = pad_index;
        // Velocity from strike height: bottom of the pad hits hardest,
        // the same depth convention as the keyboard widget.
        const auto r = PadRect(pad_index);
        const float depth = (event.position.y - r.y) / std::max(1.0f, r.height);
        Strike(pad_index, 0.25f + 0.75f * depth);
        return true;
    }

    case Event::Type::MouseUp: {
        if (event.mouse_button != MouseButton::Left) return false;
        if (mouse_pad_ >= 0) {
            Pad& pad = pads_[mouse_pad_];
            pad.pressed = false;
            const int note = pad.note >= 0 ? pad.note : 36 + mouse_pad_;
            if (on_release_) {
                on_release_(note);
            }
            mouse_pad_ = -1;
            Invalidate();
            return true;
        }
        return false;
    }

    default:
        return false;
    }
}

void DrumPads::Render(Rendering::Renderer& renderer,
                      const Theme::Tokens& tokens) {
    if (bounds_.width < 30.0f || bounds_.height < 20.0f) {
        return;
    }
    const bool enabled = IsEnabled();
    Rendering::TextStyle label_style;
    label_style.size = 10.0f;
    label_style.weight = 500;

    for (int i = 0; i < static_cast<int>(pads_.size()); ++i) {
        const Pad& pad = pads_[i];
        const auto r = PadRect(i);
        // Base: tinted rubber; strike flash brightens toward the pad
        // hue — pads light up where they're hit.
        const float lit = enabled ? pad.flash : 0.0f;
        const float base = enabled ? 0.22f : 0.15f;
        Theme::Color fill{
            base + pad.r * lit * 0.78f,
            base + pad.g * lit * 0.78f,
            base + pad.b * lit * 0.78f,
            1.0f};
        renderer.FillRect(r, fill, 6.0f);
        renderer.StrokeRect(r, tokens.border, 1.0f, 6.0f);
        // Pressed sink: the pad inverts its border slightly inward —
        // physical pads depress.
        if (pad.pressed) {
            renderer.StrokeRect({r.x + 2.0f, r.y + 2.0f, r.width - 4.0f, r.height - 4.0f},
                                tokens.muted, 1.0f, 4.0f);
        }
        if (!pad.label.empty()) {
            label_style.color = lit > 0.3f ? tokens.accent_foreground : tokens.muted;
            const auto measured = renderer.MeasureText(pad.label, label_style);
            renderer.DrawText(pad.label,
                              {r.x + (r.width - measured.width) * 0.5f,
                               r.y + (r.height - measured.height) * 0.5f,
                               measured.width + 2.0f, measured.height + 1.0f},
                              label_style);
        }
    }

    if (IsFocusRingVisible()) {
        renderer.StrokeRect({bounds_.x - 2.0f, bounds_.y - 2.0f,
                             bounds_.width + 4.0f, bounds_.height + 4.0f},
                            tokens.ring, 1.5f, 6.0f);
    }
}

std::string DrumPads::GetDebugText() const {
    return "DrumPads " + std::to_string(rows_) + "x" + std::to_string(cols_);
}

} // namespace XER::UI::Widgets
