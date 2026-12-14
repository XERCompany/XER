#ifndef XER_UI_WIDGETS_TRANSPORT_BAR_H
#define XER_UI_WIDGETS_TRANSPORT_BAR_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Transport bar — the DAW transport row (audio-ui Transport model):
// rewind, play/pause, stop, record, loop as one control cluster with
// the universal hardware conventions: play toggles pause, stop returns
// to zero, record arms red, loop cycles the selection. Space toggles
// play when focused — the universal transport key.
//
// The widget is stateless about time: the host owns the transport
// model and mirrors state back through Setters.
class TransportBar final : public Widget {
public:
    static std::shared_ptr<TransportBar> Create();

    void SetPlaying(bool playing);
    void SetRecording(bool recording);
    void SetLooping(bool looping);
    bool IsPlaying() const { return playing_; }

    // Position display, host-formatted (bars.beats.ticks or timecode).
    void SetPositionText(std::string text);

    void SetOnPlay(std::function<void()> cb);        // toggle play/pause
    void SetOnStop(std::function<void()> cb);
    void SetOnRewind(std::function<void()> cb);      // return to zero
    void SetOnRecord(std::function<void()> cb);      // toggle record arm
    void SetOnLoop(std::function<void()> cb);        // toggle loop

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
    TransportBar();

    bool playing_ = false;
    bool recording_ = false;
    bool looping_ = false;
    std::string position_text_ = "0:00.000";

    Layout::Rect bounds_{};
    std::function<void()> on_play_, on_stop_, on_rewind_, on_record_, on_loop_;

    enum class Button { Rewind, Play, Stop, Record, Loop };
    Layout::Rect ButtonRect(Button which) const;
    void Press(Button which);
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TRANSPORT_BAR_H
