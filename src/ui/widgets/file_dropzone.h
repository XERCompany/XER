#ifndef XER_UI_WIDGETS_FILE_DROPZONE_H
#define XER_UI_WIDGETS_FILE_DROPZONE_H

#include <functional>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// File drop target in the universal upload affordance shape: dashed
// border, centered hint, accent flash while a drag should be over it,
// click falls back to a browse action. Handles the widget-tree FileDrop
// event (OS shell drops are plumbed through the window layer); callers
// receive the dropped paths and decide what to load.
class FileDropzone final : public Widget {
public:
    FileDropzone();

    void SetHint(std::string hint);
    // Fired with the dropped paths — first newline-separated entry first.
    void SetOnDrop(std::function<void(const std::vector<std::string>&)> callback);
    // Fired on click — the browse fallback every dropzone must have,
    // since some users never drag.
    void SetOnBrowse(std::function<void()> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;
    void Tick(double dt_seconds) override;

    Layout::Size GetMinSize() const override { return {160.0f, 72.0f}; }
    Layout::Size GetPreferredSize() const override { return {320.0f, 120.0f}; }
    Layout::Size GetMaxSize() const override { return {100000.0f, 100000.0f}; }

private:
    std::string hint_ = "Drop files here or click to browse";
    std::function<void(const std::vector<std::string>&)> on_drop_;
    std::function<void()> on_browse_;
    bool hovered_ = false;
    // Brief accent flash after a successful drop — confirmation without
    // a toast, since the drop itself is the action.
    double flash_clock_ = -1.0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_FILE_DROPZONE_H
