#ifndef XER_UI_WIDGETS_WHEEL_PICKER_H
#define XER_UI_WIDGETS_WHEEL_PICKER_H

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Wheel picker — the iOS-style drum: rows sit on a cylinder, a flick
// coasts with scroll friction and eases onto a row, a slow release
// settles on the nearest. Rows fade toward the rim, the center band
// highlights the value, and a drag past the ends rubber-bands.
// Keyboard: arrows move one row, Page keys five, Home/End the
// extremes. Motion model after the eased.dev/hairline-ui drums:
// release velocity projected forward, exponential decay onto the
// target row, value committed as the wheel comes to rest.
class WheelPicker final : public Widget {
public:
    static std::shared_ptr<WheelPicker> Create();

    void SetItems(std::vector<std::string> items);
    void SetSelectedIndex(int index);
    int GetSelectedIndex() const { return selected_; }
    void SetOnSelect(std::function<void(int)> cb);
    // Wrap-around drums (minutes, hours) loop forever; bounded drums
    // rubber-band past the ends.
    void SetLooping(bool looping);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    WheelPicker();

    // Position is in row units: 0.0 = first row centered.
    void SettleOntoNearest();
    void CommitIfResting();
    float ClampPosition(float pos) const;

    std::vector<std::string> items_;
    int selected_ = 0;
    bool looping_ = false;

    // Scroll state: position in fractional rows, velocity in rows/sec.
    float position_ = 0.0f;
    float velocity_ = 0.0f;
    bool dragging_ = false;
    float drag_grab_pos_ = 0.0f;
    float drag_grab_y_ = 0.0f;
    bool resting_committed_ = true;
    // Velocity sampling from the last ~90ms of drag movement.
    std::vector<std::pair<std::chrono::steady_clock::time_point, float>>
        drag_samples_;
    // Exponential settle animation toward settle_target_.
    bool settling_ = false;
    float settle_target_ = 0.0f;

    std::function<void(int)> on_select_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_WHEEL_PICKER_H
