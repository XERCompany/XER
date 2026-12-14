#ifndef XER_UI_WIDGETS_BAR_LIST_H
#define XER_UI_WIDGETS_BAR_LIST_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Bar list — the ranked proportional-bars list: label on the left,
// value on the right, a bar filling behind each row proportional to
// the maximum row. The standard "top pages / referrers / countries"
// dashboard visualization — and in audio contexts, top CPU
// consumers, most-used presets, plugin counts. Bars animate to width
// so updates read as change rather than replacement.
class BarList final : public Widget {
public:
    struct Row {
        std::string label;
        float value = 0.0f;
    };

    static std::shared_ptr<BarList> Create();

    void SetRows(std::vector<Row> rows);
    void SetUnit(std::string unit);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    BarList();

    std::vector<Row> rows_;
    std::vector<float> animated_;  // per-row animated fraction 0..1
    std::string unit_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_BAR_LIST_H
