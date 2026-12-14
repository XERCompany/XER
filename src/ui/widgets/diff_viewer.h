#ifndef XER_UI_WIDGETS_DIFF_VIEWER_H
#define XER_UI_WIDGETS_DIFF_VIEWER_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Diff viewer — a unified line diff of two texts: removed lines tinted
// red with a minus, added green with a plus, unchanged context plain.
// The diff is a simple LCS over lines (correct if not minimal for
// pathological inputs); context runs longer than a few lines fold into
// a "… N unchanged lines" gap row. Line numbers for both sides.
class DiffViewer final : public Widget {
public:
    static std::shared_ptr<DiffViewer> Create();

    void SetTexts(const std::string& old_text, const std::string& new_text);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    DiffViewer();

    enum class Kind { Context, Added, Removed, Gap };
    struct Row {
        Kind kind;
        std::string text;
        int old_no = 0;
        int new_no = 0;
        int gap_count = 0;  // for Gap rows
    };

    void Rebuild();

    std::string old_text_;
    std::string new_text_;
    std::vector<Row> rows_;
    float scroll_ = 0.0f;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_DIFF_VIEWER_H
