#ifndef XER_UI_WIDGETS_STEPPER_H
#define XER_UI_WIDGETS_STEPPER_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Stepper — the wizard/checkout progress indicator: numbered circles
// joined by connector lines, the current step filled, completed steps
// checked, upcoming steps ghosted. Purely presentational in the APG
// reading — the steps announce position in a process, they are not a
// tab list — so no click handling; navigation belongs to the wizard's
// Back/Next buttons.
class Stepper final : public Widget {
public:
    static std::shared_ptr<Stepper> Create();

    void SetSteps(std::vector<std::string> labels);
    // Index of the current step; steps before it render complete.
    void SetCurrent(int current);
    int GetCurrent() const { return current_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    Stepper();

    std::vector<std::string> steps_;
    int current_ = 0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_STEPPER_H
