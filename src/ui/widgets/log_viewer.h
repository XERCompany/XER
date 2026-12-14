#ifndef XER_UI_WIDGETS_LOG_VIEWER_H
#define XER_UI_WIDGETS_LOG_VIEWER_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Log viewer — a monospaced scrollback for streamed text: level
// coloring (error red, warn amber, info foreground, debug muted),
// follow-tail auto-scroll that pauses when the user scrolls up and
// resumes on scroll-to-bottom or End, per the streaming-log consensus
// (drift-ui/wingo): never fight the user's reading position. The
// buffer is bounded — oldest lines drop past the cap.
class LogViewer final : public Widget {
public:
    enum class Level { Debug, Info, Warn, Error };

    struct Line {
        Level level = Level::Info;
        std::string text;
    };

    static std::shared_ptr<LogViewer> Create();

    void AppendLine(Level level, std::string text);
    void AppendText(std::string text);  // splits on newlines
    void Clear();
    void SetMaxLines(std::size_t max_lines);
    void SetFollow(bool follow);
    bool GetFollow() const { return follow_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    LogViewer();

    std::vector<Line> lines_;
    std::size_t max_lines_ = 5000;
    float scroll_ = 0.0f;  // lines from the bottom (0 = following tail)
    float scroll_target_ = 0.0f;
    bool follow_ = true;
    int pending_new_ = 0;  // lines arrived while not following
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_LOG_VIEWER_H
