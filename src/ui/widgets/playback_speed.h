#ifndef XER_UI_WIDGETS_PLAYBACK_SPEED_H
#define XER_UI_WIDGETS_PLAYBACK_SPEED_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Playback speed control — the podcast-player rate pill: tap cycles
// the common rates (1x → 1.25x → 1.5x → 2x → 0.5x), long-press or
// right-align chevron opens the full ladder. Displayed as the bare
// rate ("1.5×") because the control IS the state — the Overcast
// principle that the best audio processing UI is a toggle, not a
// panel. Custom ladders supported for editors that want finer steps.
class PlaybackSpeed final : public Widget {
public:
    static std::shared_ptr<PlaybackSpeed> Create();

    void SetRate(float rate);
    float GetRate() const { return rate_; }
    void SetLadder(std::vector<float> rates);
    void SetOnRateChange(std::function<void(float)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    PlaybackSpeed();

    float rate_ = 1.0f;
    std::vector<float> ladder_{0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f,
                               2.0f, 3.0f};
    bool open_ = false;
    int highlight_ = -1;
    std::function<void(float)> on_change_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_PLAYBACK_SPEED_H
