#ifndef XER_UI_WIDGETS_EVENT_FEED_H
#define XER_UI_WIDGETS_EVENT_FEED_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Event feed — the status-page incident timeline: entries in reverse
// chronological order, each with a severity dot on a connecting rail,
// a title, an optional detail line and a timestamp. The severity
// palette is the status-page canon: resolved/info green-blue,
// investigating amber, identified amber, outage red — matching the
// uptime bar so the two read as one system.
class EventFeed final : public Widget {
public:
    enum class Severity { Info, Warning, Critical, Resolved };

    struct Entry {
        std::string title;
        std::string detail;
        std::string timestamp;  // preformatted — the widget doesn't locale
        Severity severity = Severity::Info;
    };

    static std::shared_ptr<EventFeed> Create();

    void SetEntries(std::vector<Entry> entries);
    void PrependEntry(Entry entry);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    EventFeed();

    std::vector<Entry> entries_;
    float scroll_ = 0.0f;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_EVENT_FEED_H
