// Audio Editor workspace: waveform/spectrogram view over an
// AudioEdit::AudioDocument, transport, and a dock with the operation
// catalog, measurements, undo history and markers.
//
//   ┌───────────────────────────────────────────────────────────┐
//   │ file · edit · transport · time · view · zoom · channels   │
//   ├───────────────────────────────────────────────┬───────────┤
//   │ overview / ruler / lanes (AudioWaveSurface) │M│ Process   │
//   │                                             │e│ Analyze   │
//   │                                             │t│ History   │
//   │                                             │r│ Markers   │
//   └─────────────────────────────────────────────┴─┴───────────┘
//
// Operations, imports and exports run on a worker thread against a
// snapshot; Tick() commits the result on the UI thread, so the document
// itself is only ever touched here.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio_edit/audio_document.h"
#include "audio_edit/audio_dsp.h"
#include "audio_edit/audio_io.h"
#include "audio_edit/audio_ops.h"
#include "lab/async_op.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {
class Button;
class Label;
class LevelMeter;
class Select;
class Surface;
class TreeView;
}

namespace XER::VideoEditor::Ui2 {

class DockTabGroup;
class HistoryPanel;
class LinearBox;
class MarkersPanel;

// Paints the document and turns pointer input into cursor, selection and
// view changes. The waveform is rasterized once per view/revision, so
// playback only repaints the playhead.
class AudioWaveSurface final : public XER::UI::Widgets::Widget {
public:
    enum class View { Waveform, Spectrogram, Both };

    struct Hooks {
        std::function<void()> on_changed;              // cursor/selection
        std::function<void(std::int64_t)> on_seek;     // committed click
        std::function<void(XER::UI::Layout::Point)> on_context_menu;
        std::function<bool(const XER::UI::Widgets::Event&)> on_event;
    };

    static std::shared_ptr<AudioWaveSurface> Create(Hooks hooks);

    void SetDocument(const AudioEdit::AudioDocument* doc);
    void DocumentEdited();   // rebuilds peaks, clamps cursor/selection
    void SetView(View view);
    View GetView() const { return view_; }
    void SetPlayhead(std::int64_t frame);   // -1 hides it

    std::int64_t Cursor() const { return cursor_; }
    void SetCursor(std::int64_t frame);
    AudioEdit::Range Selection() const { return selection_; }
    void SetSelection(AudioEdit::Range range);

    void ZoomBy(float factor);
    void ZoomFit();
    void ZoomTo(AudioEdit::Range range);
    void ZoomVertical(float factor);
    double FramesPerPixel() const { return frames_per_px_; }
    void EnsureVisible(std::int64_t frame);

    void Render(XER::UI::Rendering::Renderer& renderer,
                const XER::UI::Theme::Tokens& tokens) override;
    void Layout(const XER::UI::Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const XER::UI::Widgets::Event& event) override;
    XER::UI::Layout::Size GetMinSize() const override {
        return {240.0f, 160.0f};
    }
    XER::UI::Layout::Size GetPreferredSize() const override {
        return {900.0f, 480.0f};
    }
    XER::UI::Layout::Size GetMaxSize() const override {
        return {100000.0f, 100000.0f};
    }

private:
    enum class Drag { None, Select, Pan, Overview };

    explicit AudioWaveSurface(Hooks hooks);
    XER::UI::Layout::Rect OverviewRect() const;
    XER::UI::Layout::Rect RulerRect() const;
    XER::UI::Layout::Rect LanesRect() const;
    double FrameAt(float x) const;
    float XAt(double frame) const;
    void ClampView();
    void RebuildLanes(const XER::UI::Theme::Tokens& tokens);
    void RebuildOverview(const XER::UI::Theme::Tokens& tokens);

    Hooks hooks_;
    const AudioEdit::AudioDocument* doc_ = nullptr;
    AudioEdit::PeakPyramid peaks_;
    View view_ = View::Waveform;
    std::int64_t cursor_ = 0;
    std::int64_t playhead_ = -1;
    AudioEdit::Range selection_;
    double first_frame_ = 0.0;
    double frames_per_px_ = 1.0;
    float amplitude_ = 1.0f;
    bool fit_pending_ = true;
    Drag drag_ = Drag::None;
    std::int64_t anchor_ = 0;
    float drag_x_ = 0.0f;
    double last_click_ = -1.0;

    std::vector<std::uint8_t> lanes_bgra_;
    int lanes_w_ = 0, lanes_h_ = 0;
    bool lanes_dirty_ = true;
    std::vector<std::uint8_t> overview_bgra_;
    int overview_w_ = 0;
    bool overview_dirty_ = true;
};

class AudioWorkspace final : public XER::UI::Widgets::Widget {
public:
    struct Hooks {
        std::function<void(const std::string&, bool is_error)> on_status;
        // The rendered file for the timeline; clip_id is the clip the
        // audio came from, "" when it was opened as a file.
        std::function<void(const std::string& path,
                           const std::string& clip_id)>
            on_send_to_timeline;
    };

    static std::shared_ptr<AudioWorkspace> Create(Hooks hooks);
    ~AudioWorkspace() override;

    // ---- files ----
    void NewDocument(AudioEdit::Pcm pcm = {}, std::string name = "Untitled");
    void OpenDialog();
    // `select_seconds` pre-selects the span a timeline clip uses.
    void OpenPath(const std::string& utf8_path,
                  const std::string& clip_id = {},
                  double select_begin = 0.0, double select_end = 0.0);
    void Save(bool choose_path);
    void SaveTo(const std::string& utf8_path,
                const AudioEdit::AudioFormat& format, int kbps);
    void SendToTimeline();
    bool IsDirty() const;
    // Runs `proceed` now, or after the user agrees to drop unsaved edits.
    void GuardUnsaved(std::function<void()> proceed);
    AudioEdit::AudioDocument* Doc() { return doc_.get(); }

    // ---- editing ----
    // The selection, or the whole file when nothing is selected.
    AudioEdit::Range Target() const;
    void Cut();
    void Copy();
    void Paste();
    void Delete();
    void Trim();
    void SilenceSelection();
    void SelectAll();
    void Undo();
    void Redo();
    void AddMarker();
    void RunOp(const std::string& id, const std::vector<float>& params);
    void PreviewOp(const std::string& id, const std::vector<float>& params);
    void LearnNoise();
    void SetChannelMask(AudioEdit::ChannelMask mask);

    // ---- transport ----
    void TogglePlay();
    void StopTransport();
    void ToggleRecord(bool loopback);

    AudioWaveSurface* Wave() const { return wave_.get(); }
    bool Busy() const { return on_job_done_ != nullptr; }
    // Waits for the worker and commits its result (headless drivers).
    void FlushJobs();

    void Render(XER::UI::Rendering::Renderer& renderer,
                const XER::UI::Theme::Tokens& tokens) override;
    void Layout(const XER::UI::Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const XER::UI::Widgets::Event& event) override;
    void Tick(double dt_seconds) override;
    XER::UI::Layout::Size GetMinSize() const override {
        return {760.0f, 360.0f};
    }
    XER::UI::Layout::Size GetPreferredSize() const override {
        return {1200.0f, 640.0f};
    }
    XER::UI::Layout::Size GetMaxSize() const override {
        return {100000.0f, 100000.0f};
    }

private:
    explicit AudioWorkspace(Hooks hooks);
    void BuildTopBar();
    void BuildDock();
    void SelectOp(const std::string& id);
    std::vector<float> PanelParams() const;
    void Status(const std::string& text, bool is_error = false);
    // Runs `work` on the worker; `done` runs in Tick() on success.
    void StartJob(const std::string& label,
                  XER::VideoEditor::Lab::AsyncOp::Work work,
                  std::function<void()> done);
    void AfterEdit();
    void SyncChrome();
    void PlayRange(std::shared_ptr<const AudioEdit::Pcm> pcm,
                   AudioEdit::Range range, bool preview);
    void ShowContextMenu(XER::UI::Layout::Point at);
    void PumpAnalysis(double dt_seconds);
    void PaintAnalysis(XER::UI::Rendering::Renderer& renderer,
                       const XER::UI::Layout::Rect& rect,
                       const XER::UI::Theme::Tokens& tokens);

    Hooks hooks_;
    std::unique_ptr<AudioEdit::AudioDocument> doc_;
    AudioEdit::Pcm clipboard_;
    AudioEdit::NoiseProfile noise_;
    AudioEdit::ChannelMask mask_ = AudioEdit::ChannelMask::All;
    std::string origin_clip_;
    const AudioEdit::AudioFormat* save_format_ = nullptr;
    int save_kbps_ = 256;
    std::string op_id_;

    AudioEdit::AudioPlayer player_;
    AudioEdit::AudioRecorder recorder_;
    bool loop_ = false;
    // Offset of the previewed excerpt in the document; -1 = not a preview.
    std::int64_t preview_base_ = -1;
    bool was_playing_ = false;

    XER::VideoEditor::Lab::AsyncOp job_;
    std::string job_label_;
    std::function<void()> on_job_done_;

    struct Analysis {
        AudioEdit::LevelStats stats;
        std::vector<float> spectrum;
        int sample_rate = 0;
    };
    XER::VideoEditor::Lab::AsyncOp analysis_job_;
    std::shared_ptr<Analysis> analysis_pending_;
    std::shared_ptr<Analysis> analysis_;
    std::uint64_t analysis_key_ = 0;
    std::uint64_t analysis_wanted_ = 0;
    double analysis_idle_ = 0.0;

    std::shared_ptr<LinearBox> top_bar_;
    std::shared_ptr<AudioWaveSurface> wave_;
    std::shared_ptr<XER::UI::Widgets::LevelMeter> meter_;
    std::shared_ptr<DockTabGroup> dock_;
    std::shared_ptr<XER::UI::Widgets::Label> time_label_;
    std::shared_ptr<XER::UI::Widgets::Label> info_label_;
    std::shared_ptr<XER::UI::Widgets::Button> undo_btn_, redo_btn_,
        play_btn_, record_btn_, loop_btn_, apply_btn_, preview_btn_,
        learn_btn_;
    std::vector<std::shared_ptr<XER::UI::Widgets::Button>> mask_btns_;
    std::vector<std::shared_ptr<XER::UI::Widgets::Button>> view_btns_;
    std::shared_ptr<XER::UI::Widgets::TreeView> op_tree_;
    std::shared_ptr<LinearBox> op_params_;
    std::shared_ptr<XER::UI::Widgets::Surface> op_help_;
    std::vector<std::function<float()>> param_getters_;
    std::shared_ptr<XER::UI::Widgets::Surface> analysis_surface_;
    std::shared_ptr<HistoryPanel> history_panel_;
    std::shared_ptr<MarkersPanel> markers_panel_;
};

// Headless smoke ("audio_workspace"): drives the workspace through a real
// WidgetTree. "" on success.
std::string Ui2AudioWorkspaceSmoke();

}  // namespace XER::VideoEditor::Ui2
