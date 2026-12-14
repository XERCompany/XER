#include "media/router/media_router_dialog.h"

#include <algorithm>

namespace XER::Media {

void MediaRouterDialog::OpenSinkPicker(const MediaSource& source,
                                       std::vector<MediaSink> sinks,
                                       PickCallback cb) {
    mode_ = Mode::kSinkPicker;
    entries_.clear();
    for (auto& sink : sinks) {
        Entry e;
        e.sink = std::move(sink);
        entries_.push_back(std::move(e));
    }
    pick_cb_ = std::move(cb);
    open_ = true;
}

void MediaRouterDialog::OpenRouteManager(std::vector<Entry> active_routes) {
    mode_ = Mode::kRouteManager;
    entries_ = std::move(active_routes);
    pick_cb_ = nullptr;
    open_ = true;
}

void MediaRouterDialog::SelectSink(std::size_t index) {
    if (!open_ || mode_ != Mode::kSinkPicker ||
        index >= entries_.size())
        return;
    auto cb = std::move(pick_cb_);
    pick_cb_ = nullptr;
    const MediaSink chosen = entries_[index].sink;
    open_ = false;
    if (cb) cb(chosen);
}

void MediaRouterDialog::RequestStopRoute(RouteId route) {
    if (!open_ || mode_ != Mode::kRouteManager) return;
    if (stop_handler && stop_handler(route)) {
        entries_.erase(
            std::remove_if(entries_.begin(), entries_.end(),
                           [route](const Entry& e) {
                               return e.route == route;
                           }),
            entries_.end());
    }
}

void MediaRouterDialog::Close() {
    open_ = false;
    // Cancelling a sink pick reports an empty selection.
    if (mode_ == Mode::kSinkPicker && pick_cb_) {
        auto cb = std::move(pick_cb_);
        pick_cb_ = nullptr;
        cb(MediaSink{});
    }
}

}  // namespace XER::Media
