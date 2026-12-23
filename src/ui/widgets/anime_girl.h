// anime_girl.h — procedural anime companion character for XER surfaces.
//
// AnimeGirl renders an anime-style girl entirely from rounded-rect and
// gradient primitives — no image assets, resolution independent — and
// animates herself through the widget tree's startRequestAnimation:
//
//   * blinking every few seconds (randomized, eased close/open)
//   * breathing (slow vertical bob of the whole bust)
//   * hair sway (phase-shifted lateral drift of the side locks)
//   * pupil tracking — her gaze follows the cursor over the window
//   * talking mouth cycles for voice/TTS integrations
//
// The character lives in a normalized 100x140 design space scaled to the
// widget bounds, so she stays crisp at any size. Colors and hair/eye style
// are customizable per instance for different characters.
#pragma once

#include <cstdint>
#include <memory>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

class AnimeGirl final : public Widget {
public:
    struct Palette {
        Theme::Color skin{1.0f, 0.87f, 0.80f, 1.0f};
        Theme::Color skin_shadow{0.98f, 0.76f, 0.68f, 1.0f};
        Theme::Color hair{0.35f, 0.22f, 0.45f, 1.0f};      // violet-tinged brown
        Theme::Color hair_shine{0.55f, 0.38f, 0.70f, 1.0f};
        Theme::Color iris{0.30f, 0.62f, 0.85f, 1.0f};      // bright teal
        Theme::Color blush{1.0f, 0.60f, 0.65f, 0.45f};
        Theme::Color mouth{0.75f, 0.35f, 0.40f, 1.0f};
        Theme::Color collar{0.25f, 0.35f, 0.65f, 1.0f};
    };

    AnimeGirl();
    static std::shared_ptr<AnimeGirl> Create();

    void SetPalette(const Palette& palette);
    // Talking drives the mouth open/close cycle (voice playback, TTS).
    void SetTalking(bool talking);
    bool IsTalking() const { return talking_; }

    // Widget.
    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    Layout::Size GetMinSize() const override { return {60.0f, 84.0f}; }
    Layout::Size GetPreferredSize() const override { return {200.0f, 280.0f}; }
    Layout::Size GetMaxSize() const override { return {520.0f, 728.0f}; }
    bool HandleEvent(const Event& event) override;

    // The frame subscription is lazy (first render) and leaves with her.
    ~AnimeGirl() override;

private:
    // Animation state, advanced by the rAF callback.
    float time_ = 0.0f;
    float blink_clock_ = 2.0f;     // countdown to the next blink
    float blink_phase_ = -1.0f;    // <0 idle, else seconds into the blink
    float pupil_x_ = 0.0f;
    float pupil_y_ = 0.0f;
    float pupil_tx_ = 0.0f;
    float pupil_ty_ = 0.0f;
    bool talking_ = false;
    bool mouse_seen_ = false;
    std::uint64_t raf_id_ = 0;
    WidgetTree* raf_tree_ = nullptr;
    Palette palette_;

    void Tick(double dt);
    float EyeOpenScale() const;    // 1 open, ~0.05 closed mid-blink
    float MouthOpen() const;       // 0 closed .. 1 fully open (talking)
    Layout::Rect Design(float x, float y, float w, float h) const;
    void DrawEye(Rendering::Renderer& r, float cx, float cy, bool mirror) const;

    Layout::Rect bounds_{};
};

}  // namespace XER::UI::Widgets
