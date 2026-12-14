#ifndef XER_UI_WIDGETS_ARRANGEMENT_TIMELINE_H
#define XER_UI_WIDGETS_ARRANGEMENT_TIMELINE_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Arrangement timeline — the multitrack lane view at the center of
// every DAW: tracks stacked vertically, time flowing left to right,
// clips as colored bars that drag along their lane and trim at the
// edges, and the playhead sweeping across.
//
// Interaction follows the Pro Tools/Ableton consensus: drag a clip
// body to move it in time (it cannot leave its lane — vertical moves
// are a deliberate mode in real DAWs, not an accident of sloppy
// dragging), drag either edge to trim, scroll wheel zooms the time
// axis around the cursor position so the point under the mouse stays
// anchored.
class ArrangementTimeline final : public Widget {
public:
    struct Clip {
        int track = 0;
        float start = 0.0f;  // beats
        float length = 4.0f; // beats
        std::string label;
        float hue = 0.55f;   // 0..1 color identity for the clip family
        // Fades in beats — every region carries a fade at each end
        // (Ardour's model): they de-click the edges by default and
        // become musical transitions as they grow.
        float fade_in = 0.0f;
        float fade_out = 0.0f;
    };

    static std::shared_ptr<ArrangementTimeline> Create();

    void SetTrackCount(int tracks);
    int GetTrackCount() const { return track_count_; }
    void SetTrackName(int track, std::string name);

    void SetClips(std::vector<Clip> clips);
    const std::vector<Clip>& GetClips() const { return clips_; }
    void SetOnClipsChanged(std::function<void(const std::vector<Clip>&)> callback);

    // Beats visible across the width — the zoom level.
    void SetVisibleBeats(float beats);
    void SetScrollBeat(float beat);
    void SetPlayheadBeat(float beat) { playhead_beat_ = beat; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    ArrangementTimeline();

    Layout::Rect LaneRect() const;
    float TrackHeight() const;
    float BeatAtX(float x) const;
    float XAtBeat(float beat) const;
    int ClipAt(Layout::Point point, int* edge) const;  // edge: -1/+1 trim, 0 body, -2/+2 fade grips (top corners)
    void NotifyChanged();

    int track_count_ = 4;
    std::vector<std::string> track_names_;
    std::vector<Clip> clips_;
    std::function<void(const std::vector<Clip>&)> on_clips_changed_;

    float visible_beats_ = 32.0f;
    float scroll_beat_ = 0.0f;
    float playhead_beat_ = -1.0f;

    int drag_index_ = -1;
    int drag_edge_ = 0;
    float drag_grab_offset_ = 0.0f;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_ARRANGEMENT_TIMELINE_H
