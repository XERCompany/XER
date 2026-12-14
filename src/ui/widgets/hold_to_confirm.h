#ifndef XER_UI_WIDGETS_HOLD_TO_CONFIRM_H
#define XER_UI_WIDGETS_HOLD_TO_CONFIRM_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Hold-to-confirm button — the destructive-action pattern that
// replaces the confirmation dialog with a sustained press: the user
// holds the button while a fill sweeps across it, and the action only
// fires when the fill completes. Releasing early cancels.
//
// Why it exists: a confirmation dialog is a habituation trap — users
// learn to click "Confirm" reflexively because it usually doesn't
// matter. A hold can't be completed by muscle memory, so the cost of
// the destructive action is paid in attention rather than in a click.
// Used by iOS (slide to power off), Linear, Vercel deletes.
class HoldToConfirm final : public Widget {
public:
    static std::shared_ptr<HoldToConfirm> Create();

    void SetLabel(std::string label);
    // Seconds the press must be sustained; 1.0-1.5 is the consensus
    // range — long enough to demand intent, short enough not to annoy.
    void SetHoldDuration(double seconds) { hold_seconds_ = seconds > 0.2 ? seconds : 0.2; }
    // Fires exactly once, when the fill completes.
    void SetOnConfirm(std::function<void()> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    HoldToConfirm();

    std::string label_ = "Hold to confirm";
    double hold_seconds_ = 1.2;
    double held_ = 0.0;
    bool holding_ = false;
    bool fired_ = false;
    std::function<void()> on_confirm_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_HOLD_TO_CONFIRM_H
