/**
 * MediaRouterDialog — dialog logic for the user-facing Media Router
 * Dialog (design doc: users choose the destination sink for new routes
 * and view/stop active routes through it; pulled up by clicking the
 * router icon or at an application's request via the Presentation API).
 *
 * This is the logic layer only — the Views binding renders it. MRPs may
 * inject custom content per route kind (design doc security note: that
 * content is rendered out-of-process).
 */
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "media/router/media_route.h"

namespace XER::Media {

class MediaRouterDialog {
public:
    enum class Mode : std::uint8_t {
        // Picking a sink for a pending route request.
        kSinkPicker,
        // Viewing/controlling active routes.
        kRouteManager,
    };

    struct Entry {
        // Sink-picker rows carry a sink; route rows carry a route id.
        MediaSink sink;
        RouteId route = kInvalidRouteId;
        std::string custom_content;  // MRP-injected inline controls
    };

    // Opens the picker for |source|; the callback runs on selection
    // (empty sink id = user cancelled).
    using PickCallback = std::function<void(const MediaSink& chosen)>;
    void OpenSinkPicker(const MediaSource& source,
                        std::vector<MediaSink> sinks, PickCallback cb);

    // Opens the manager listing active routes.
    void OpenRouteManager(std::vector<Entry> active_routes);

    Mode mode() const { return mode_; }
    const std::vector<Entry>& entries() const { return entries_; }
    bool open() const { return open_; }

    // User actions.
    void SelectSink(std::size_t index);
    void RequestStopRoute(RouteId route);
    void Close();

    // Routed to MediaRouter::TerminateRoute by the host.
    std::function<bool(RouteId)> stop_handler;

private:
    Mode mode_ = Mode::kSinkPicker;
    std::vector<Entry> entries_;
    PickCallback pick_cb_;
    bool open_ = false;
};

}  // namespace XER::Media
