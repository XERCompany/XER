#ifndef XER_UI_WIDGETS_VALUE_DISPLAY_H
#define XER_UI_WIDGETS_VALUE_DISPLAY_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Value display — the LCD-style numeric readout (audio-ui Value
// Display / LCD models): a parameter's value in steady monospace-ish
// figures with its unit, under or beside a caption. Read-only: the
// editing counterpart is the scrub number field. Used for tempo,
// frequency, level, time — any reading the user watches but does not
// type into.
class ValueDisplay final : public Widget {
public:
    static std::shared_ptr<ValueDisplay> Create();

    // Value with unit and precision: the widget formats, or pass a
    // preformatted string through SetText for non-numeric readings.
    void SetValue(double value, int precision = 1);
    void SetText(std::string text);
    void SetUnit(std::string unit);        // "Hz", "dB", "bpm"...
    void SetCaption(std::string caption);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    ValueDisplay();

    std::string text_ = "0.0";
    std::string unit_;
    std::string caption_;
    Layout::Rect bounds_{};
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_VALUE_DISPLAY_H
