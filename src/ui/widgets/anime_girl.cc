#include "widgets/anime_girl.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "widgets/widget_tree.h"

namespace XER::UI::Widgets {

namespace {

constexpr float kDesignW = 100.0f;
constexpr float kDesignH = 140.0f;
constexpr float kPi = 3.14159265358979f;

Theme::Color Scale(Theme::Color c, float k) {
    return {c.r * k, c.g * k, c.b * k, c.a};
}


}  // namespace

AnimeGirl::AnimeGirl() = default;

AnimeGirl::~AnimeGirl() {
    if (raf_id_ != 0 && raf_tree_) raf_tree_->CancelRequestAnimation(raf_id_);
}

std::shared_ptr<AnimeGirl> AnimeGirl::Create() {
    return std::shared_ptr<AnimeGirl>(new AnimeGirl());
}

void AnimeGirl::SetPalette(const Palette& palette) {
    palette_ = palette;
    Invalidate();
}

void AnimeGirl::SetTalking(bool talking) {
    talking_ = talking;
}

void AnimeGirl::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

// Maps the 100x140 design space into the widget bounds, uniformly scaled
// and centered, with the breathing bob applied to every element.
Layout::Rect AnimeGirl::Design(float x, float y, float w, float h) const {
    const float scale = std::min(bounds_.width / kDesignW, bounds_.height / kDesignH);
    const float ox = bounds_.x + (bounds_.width - kDesignW * scale) * 0.5f;
    const float oy = bounds_.y + (bounds_.height - kDesignH * scale) * 0.5f;
    const float bob = std::sin(time_ * 2.0f * kPi / 3.8f) * 1.1f * scale;
    return {ox + x * scale, oy + y * scale + bob, w * scale, h * scale};
}

float AnimeGirl::EyeOpenScale() const {
    if (blink_phase_ < 0.0f) return 1.0f;
    // Close over 70ms, hold 40ms, reopen over 110ms — cosine-eased ends.
    constexpr float close_t = 0.07f, hold_t = 0.04f, open_t = 0.11f;
    if (blink_phase_ < close_t)
        return 1.0f - 0.95f * (0.5f - 0.5f * std::cos(kPi * blink_phase_ / close_t));
    if (blink_phase_ < close_t + hold_t) return 0.05f;
    const float t = blink_phase_ - close_t - hold_t;
    if (t < open_t)
        return 0.05f + 0.95f * (0.5f - 0.5f * std::cos(kPi * t / open_t));
    return 1.0f;
}

float AnimeGirl::MouthOpen() const {
    if (!talking_) return 0.0f;
    // Syllable-ish cadence: two mixed sines read as speech rhythm.
    const float v = std::sin(time_ * 11.0f) * 0.6f + std::sin(time_ * 4.7f) * 0.4f;
    return std::clamp(v * 0.5f + 0.5f, 0.0f, 1.0f);
}

void AnimeGirl::Tick(double dt) {
    time_ += static_cast<float>(dt);
    // Blink scheduling: randomized intervals feel alive without any RNG
    // dependency — the fractional part of a fast sine is irregular enough.
    if (blink_phase_ >= 0.0f) {
        blink_phase_ += static_cast<float>(dt);
        if (blink_phase_ > 0.22f) blink_phase_ = -1.0f;
    } else {
        blink_clock_ -= static_cast<float>(dt);
        if (blink_clock_ <= 0.0f) {
            blink_phase_ = 0.0f;
            blink_clock_ = 2.4f + 2.8f * (0.5f + 0.5f * std::sin(time_ * 13.73f));
        }
    }
    // Pupils ease toward the cursor target; slow drift back to center when
    // the mouse leaves the window.
    if (!mouse_seen_) {
        pupil_tx_ = std::sin(time_ * 0.43f) * 0.8f;
        pupil_ty_ = std::sin(time_ * 0.31f) * 0.4f;
    }
    const float follow = std::min(1.0f, static_cast<float>(dt) * 9.0f);
    pupil_x_ += (pupil_tx_ - pupil_x_) * follow;
    pupil_y_ += (pupil_ty_ - pupil_y_) * follow;
    Invalidate();
}

bool AnimeGirl::HandleEvent(const Event& event) {
    if (event.type != Event::Type::MouseMove) return false;
    // Gaze target in design space: eyes sit at y~58, ±2.2 units of travel.
    if (bounds_.width <= 0.0f) return false;
    const float scale = std::min(bounds_.width / kDesignW, bounds_.height / kDesignH);
    const float cx = bounds_.x + bounds_.width * 0.5f;
    const float cy = bounds_.y + bounds_.height * 0.42f;
    pupil_tx_ = std::clamp((event.position.x - cx) / (scale * 26.0f), -2.0f, 2.0f);
    pupil_ty_ = std::clamp((event.position.y - cy) / (scale * 26.0f), -1.6f, 1.6f);
    mouse_seen_ = true;
    return false;
}

void AnimeGirl::DrawEye(Rendering::Renderer& r, float cx, float cy, bool mirror) const {
    const float open = EyeOpenScale();
    constexpr float w = 11.5f, h = 14.5f;
    const float dh = h * open;
    const float top = cy - dh * 0.5f;
    // Sclera.
    r.FillRect(Design(cx - w * 0.5f, top, w, dh), {1, 1, 1, 1}, w * 0.5f * bounds_.width / kDesignW);
    if (open > 0.25f) {
        // Iris rides the pupil target; the whole group shifts as one.
        const float ix = cx + pupil_x_ * (mirror ? 1.0f : 1.0f);
        const float iy = cy + pupil_y_;
        const float ir = 5.1f * open;
        r.FillRectRadialGradient(Design(ix - ir, iy - ir, ir * 2, ir * 2),
                                 ir * 0.5f * bounds_.width / kDesignW,
                                 {{0.0f, palette_.iris}, {1.0f, Scale(palette_.iris, 0.45f)}});
        const float pr = 2.2f * open;
        r.FillRect(Design(ix - pr, iy - pr, pr * 2, pr * 2), {0.08f, 0.05f, 0.12f, 1},
                   pr * bounds_.width / kDesignW);
        // Twin highlights make the eyes read as anime even at small sizes.
        const float hr = 1.5f * open;
        r.FillRect(Design(ix - ir * 0.55f - hr, iy - ir * 0.55f - hr, hr * 2, hr * 2),
                   {1, 1, 1, 0.95f}, hr * bounds_.width / kDesignW);
        const float h2 = 0.8f * open;
        r.FillRect(Design(ix + ir * 0.3f - h2, iy + ir * 0.45f - h2, h2 * 2, h2 * 2),
                   {1, 1, 1, 0.7f}, h2 * bounds_.width / kDesignW);
    }
    // Upper lash: a dark lid line that slides down as she closes her eyes —
    // at full close it is the only thing left, which reads as a shut eye.
    const float lash_y = top - 1.4f;
    r.FillRect(Design(cx - w * 0.62f, lash_y, w * 1.24f, 3.0f), Scale(palette_.hair, 0.55f),
               1.5f * bounds_.width / kDesignW);
}

void AnimeGirl::Render(Rendering::Renderer& r, const Theme::Tokens&) {
    if (bounds_.width <= 0.0f || bounds_.height <= 0.0f) return;
    if (raf_id_ == 0 && GetTree()) {
        raf_tree_ = GetTree();
        raf_id_ = raf_tree_->StartRequestAnimation([this](double dt) { Tick(dt); });
    }

    const float radius = bounds_.width / kDesignW;  // design-unit radius scale

    // Back hair mass — one big soft shape behind everything.
    r.FillRect(Design(18, 6, 64, 96), palette_.hair, 30 * radius);
    // Body: shoulders and the sailor collar.
    r.FillRect(Design(26, 92, 48, 42), palette_.collar, 16 * radius);
    r.FillRect(Design(38, 92, 24, 10), {1, 1, 1, 1}, 4 * radius);  // collar flap
    r.FillRect(Design(44, 99, 12, 22), {0.85f, 0.2f, 0.3f, 1}, 3 * radius);  // neckerchief
    // Neck.
    r.FillRect(Design(44, 82, 12, 14), palette_.skin_shadow, 5 * radius);
    // Head.
    r.FillRect(Design(26, 30, 48, 52), palette_.skin, 22 * radius);
    // Bangs: hair sheet across the forehead, slightly shiny on top.
    r.FillRect(Design(23, 12, 54, 34), palette_.hair, 16 * radius);
    r.FillRect(Design(30, 14, 40, 9), palette_.hair_shine, 4.5f * radius);
    // Side locks frame the face and sway out of phase with the breathing.
    const float sway = std::sin(time_ * 2.0f * kPi / 2.9f + 1.3f) * 1.4f;
    r.FillRect(Design(19 + sway * 0.4f, 30, 11, 58), palette_.hair, 5 * radius);
    r.FillRect(Design(70 - sway * 0.4f, 30, 11, 58), palette_.hair, 5 * radius);
    // Fringe separations: thin skin-colored gaps carve the bangs into strands.
    r.FillRect(Design(36, 40, 3.5f, 7), palette_.skin, 1.5f * radius);
    r.FillRect(Design(52, 40, 3.5f, 7), palette_.skin, 1.5f * radius);

    // Eyebrows — soft short strokes above the eyes.
    r.FillRect(Design(33, 45.5f, 10, 2.2f), Scale(palette_.hair, 0.7f), 1.1f * radius);
    r.FillRect(Design(57, 45.5f, 10, 2.2f), Scale(palette_.hair, 0.7f), 1.1f * radius);
    DrawEye(r, 38.5f, 58, false);
    DrawEye(r, 61.5f, 58, true);

    // Nose: the merest hint of one.
    r.FillRect(Design(49.4f, 65.5f, 1.6f, 2.2f), palette_.skin_shadow, 0.8f * radius);

    // Mouth: closed smile at rest, open rounded shape while talking.
    const float mo = MouthOpen();
    if (mo < 0.08f) {
        r.FillRect(Design(46, 72.5f, 8, 2.0f), palette_.mouth, 1.0f * radius);
    } else {
        const float mh = 2.0f + mo * 5.0f;
        const float mw = 8.0f - mo * 2.5f;
        r.FillRect(Design(50 - mw * 0.5f, 72.0f, mw, mh), palette_.mouth, mw * 0.5f * radius);
    }

    // Blush — soft translucent ovals high on the cheeks.
    r.FillRect(Design(28.5f, 65, 9, 4.5f), palette_.blush, 2.2f * radius);
    r.FillRect(Design(62.5f, 65, 9, 4.5f), palette_.blush, 2.2f * radius);
}

}  // namespace XER::UI::Widgets
