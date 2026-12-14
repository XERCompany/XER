#ifndef XER_UI_WIDGETS_ROCKER_SWITCH_H
#define XER_UI_WIDGETS_ROCKER_SWITCH_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Rocker switch — the hardware power-switch control from the
// audio-ui.dev taxonomy: a rectangular actuator that tilts around its
// horizontal center, pressed in at the top for ON and at the bottom
// for OFF, with the classic I/O (IEC 60417) power symbols. Where a
// toggle/switch reads as software settings, the rocker reads as power
// and circuit-level bypass — the right control for amplifier power,
// effect bypass hardwire, phantom power.
class RockerSwitch final : public Widget {
public:
    static std::shared_ptr<RockerSwitch> Create();

    void SetOn(bool on);
    bool IsOn() const { return on_; }
    void SetOnChanged(std::function<void(bool)> callback);

    // Optional caption under the switch ("POWER", "BYPASS", "+48V").
    void SetCaption(std::string caption);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    RockerSwitch();

    bool on_ = false;
    // Tilt animation position, -1 (off) .. +1 (on), spring-driven so
    // the actuator snaps like the hardware it depicts.
    float tilt_ = -1.0f;
    std::string caption_;
    std::function<void(bool)> on_changed_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_ROCKER_SWITCH_H
