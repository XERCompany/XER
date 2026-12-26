#include "audio_workspace.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <utility>

#include "file_dialogs.h"
#include "helper/path_utils.h"
#include "history_panel.h"
#include "icon_helpers.h"
#include "markers_panel.h"
#include "rendering/renderer.h"
#include "shell_prefs.h"
#include "shell_widgets.h"
#include "ve_theme.h"
#include "widgets/button.h"
#include "widgets/context_menu.h"
#include "widgets/dialog.h"
#include "widgets/label.h"
#include "widgets/level_meter.h"
#include "widgets/scrub_number_field.h"
#include "widgets/select.h"
#include "widgets/surface.h"
#include "widgets/tree_view.h"

namespace XER::VideoEditor::Ui2 {

namespace W = XER::UI::Widgets;
namespace AE = XER::VideoEditor::AudioEdit;
namespace Path = XER::Helper::Path;
using AE::Range;

namespace {

constexpr float kTopBarH = 36.0f;
constexpr float kDockW = 300.0f;
constexpr float kMeterW = 26.0f;
constexpr double kPreviewSeconds = 12.0;
constexpr int kSpectrumFft = 4096;
constexpr int kTabAnalyze = 1;

std::shared_ptr<W::Button> MakeButton(const char* icon, const char* text,
                                      const char* tip,
                                      std::function<void()> fn) {
    auto b = std::make_shared<W::Button>(text, W::ButtonStyle::Ghost);
    if (icon != nullptr) b->SetIcon(icon);
    b->SetSize(W::ButtonSize::Small);
    b->SetTooltip(tip);
    b->SetOnClick(std::move(fn));
    return b;
}

std::string FormatClock(double seconds) {
    char buf[32];
    const int m = static_cast<int>(seconds / 60.0);
    std::snprintf(buf, sizeof(buf), "%02d:%06.3f", m, seconds - m * 60.0);
    return buf;
}

std::string Baseline(const std::string& path) {
    return Path::ToUtf8(Path::FromUtf8(path).filename());
}

float ToDb(float linear) {
    return static_cast<float>(AE::LinearToDb(linear));
}

std::vector<FileFilter> SaveFilters() {
    std::vector<FileFilter> out;
    for (const AE::AudioFormat& f : AE::AudioFormats()) {
        out.push_back({f.label, std::string("*.") + f.extension});
    }
    return out;
}

}  // namespace

AudioWorkspace::AudioWorkspace(Hooks hooks) : hooks_(std::move(hooks)) {
    SetFocusable(true);
    VeIcons::InstallButtonIconResolver();
    doc_ = std::make_unique<AE::AudioDocument>(
        AE::Pcm::Silence(48000, 2, 0));

    AudioWaveSurface::Hooks wh;
    wh.on_changed = [this] { SyncChrome(); };
    wh.on_seek = [this](std::int64_t frame) {
        // Clicking while playing continues from there.
        if (player_.Playing() && preview_base_ < 0) {
            PlayRange(doc_->Snapshot(), {frame, doc_->Frames()}, false);
        }
    };
    wh.on_context_menu = [this](XER::UI::Layout::Point p) {
        ShowContextMenu(p);
    };
    wh.on_event = [this](const W::Event& e) { return HandleEvent(e); };
    wave_ = AudioWaveSurface::Create(std::move(wh));
    AddChild(wave_);

    meter_ = std::make_shared<W::LevelMeter>();
    meter_->SetChannelCount(2);
    AddChild(meter_);
    BuildTopBar();
    BuildDock();
    wave_->SetDocument(doc_.get());
    SyncChrome();
}

std::shared_ptr<AudioWorkspace> AudioWorkspace::Create(Hooks hooks) {
    return std::shared_ptr<AudioWorkspace>(
        new AudioWorkspace(std::move(hooks)));
}

AudioWorkspace::~AudioWorkspace() {
    job_.RequestCancel();
    analysis_job_.RequestCancel();
}

// ---- chrome ----

void AudioWorkspace::BuildTopBar() {
    top_bar_ = LinearBox::Create(LinearBox::Direction::Horizontal);
    top_bar_->SetSpacing(2.0f);
    top_bar_->SetPadding({6.0f, 4.0f, 6.0f, 4.0f});
    AddChild(top_bar_);
    const auto add = [this](std::shared_ptr<W::Widget> w, float fixed = 0) {
        top_bar_->Add(std::move(w), {fixed, 0.0f});
    };
    const auto gap = [&] { add(std::make_shared<W::Label>(""), 8.0f); };

    add(MakeButton("action.add", "", "New audio (Ctrl+N)", [this] {
        GuardUnsaved([this] { NewDocument(); });
    }));
    add(MakeButton("action.file_open", "",
                   "Open audio or the sound of a video (Ctrl+O)",
                   [this] { OpenDialog(); }));
    add(MakeButton("action.save", "", "Save (Ctrl+S)",
                   [this] { Save(false); }));
    add(MakeButton("tab.export", "", "Export as… (Ctrl+Shift+S)",
                   [this] { Save(true); }));
    gap();
    undo_btn_ = MakeButton("action.undo", "", "Undo", [this] { Undo(); });
    redo_btn_ = MakeButton("action.redo", "", "Redo", [this] { Redo(); });
    add(undo_btn_);
    add(redo_btn_);
    add(MakeButton("edit.razor", "", "Cut (Ctrl+X)", [this] { Cut(); }));
    gap();
    add(MakeButton("transport.skip_back", "", "To start (Home)", [this] {
        wave_->SetSelection({});
        wave_->SetCursor(0);
        wave_->EnsureVisible(0);
        SyncChrome();
    }));
    play_btn_ = MakeButton("transport.play", "",
                           "Play the selection, or from the cursor (Space)",
                           [this] { TogglePlay(); });
    add(play_btn_);
    add(MakeButton("transport.stop", "", "Stop",
                   [this] { StopTransport(); }));
    record_btn_ = MakeButton("transport.record", "",
                             "Record at the cursor (R)",
                             [this] { ToggleRecord(false); });
    record_btn_->SetCheckable(true);
    add(record_btn_);
    add(MakeButton("audio.waveform", "", "Record what the computer plays",
                   [this] { ToggleRecord(true); }));
    loop_btn_ = MakeButton("transport.loop", "", "Loop (L)", [this] {
        loop_ = !loop_;
        SyncChrome();
    });
    loop_btn_->SetCheckable(true);
    add(loop_btn_);
    time_label_ = std::make_shared<W::Label>("00:00.000");
    add(time_label_, 84.0f);

    static constexpr std::pair<const char*, const char*> kMasks[] = {
        {"L+R", "Edit both channels"},
        {"L", "Edit the left channel only"},
        {"R", "Edit the right channel only"}};
    for (int i = 0; i < 3; ++i) {
        auto b = MakeButton(nullptr, kMasks[i].first, kMasks[i].second,
                            [this, i] {
                                SetChannelMask(
                                    static_cast<AE::ChannelMask>(i));
                            });
        b->SetCheckable(true);
        mask_btns_.push_back(b);
        add(b);
    }
    gap();
    static constexpr std::pair<const char*, const char*> kViews[] = {
        {"Wave", "Waveform"},
        {"Spectral", "Spectrogram"},
        {"Both", "Waveform over spectrogram"}};
    for (int i = 0; i < 3; ++i) {
        auto b = MakeButton(
            nullptr, kViews[i].first, kViews[i].second, [this, i] {
                wave_->SetView(static_cast<AudioWaveSurface::View>(i));
                SyncChrome();
            });
        b->SetCheckable(true);
        view_btns_.push_back(b);
        add(b);
    }
    gap();
    add(MakeButton(nullptr, "−", "Zoom out (−)",
                   [this] { wave_->ZoomBy(0.5f); }));
    add(MakeButton(nullptr, "Fit", "Show the whole file (F)",
                   [this] { wave_->ZoomFit(); }));
    add(MakeButton(nullptr, "Sel", "Zoom to the selection (Z)",
                   [this] { wave_->ZoomTo(wave_->Selection()); }));
    add(MakeButton(nullptr, "+", "Zoom in (+)",
                   [this] { wave_->ZoomBy(2.0f); }));
    info_label_ = std::make_shared<W::Label>("", true);
    top_bar_->Add(info_label_, {0.0f, 1.0f});
    auto send = MakeButton("bin.add_timeline", "To timeline",
                           "Render into the media bin and the timeline",
                           [this] { SendToTimeline(); });
    send->SetStyle(W::ButtonStyle::Secondary);
    add(send);
}

void AudioWorkspace::BuildDock() {
    dock_ = DockTabGroup::Create();
    AddChild(dock_);

    // Process: operation tree over the parameters of the picked one.
    auto process = LinearBox::Create(LinearBox::Direction::Vertical);
    process->SetSpacing(6.0f);
    process->SetPadding({8.0f, 8.0f, 8.0f, 8.0f});
    op_tree_ = W::TreeView::Create();
    std::vector<W::TreeNode> groups;
    for (const AE::AudioOp& op : AE::AudioOps()) {
        if (groups.empty() || groups.back().label != op.group) {
            W::TreeNode g;
            g.id = "group:" + op.group;
            g.label = op.group;
            g.is_branch = true;
            groups.push_back(std::move(g));
        }
        W::TreeNode leaf;
        leaf.id = op.id;
        leaf.label = op.label;
        groups.back().children.push_back(std::move(leaf));
    }
    op_tree_->SetItems(std::move(groups));
    op_tree_->ExpandAll();
    op_tree_->SetOnSelectionChanged([this] {
        const std::string id = op_tree_->GetSelectedId();
        if (AE::FindAudioOp(id) != nullptr && id != op_id_) SelectOp(id);
    });
    process->Add(op_tree_, {0.0f, 1.0f});
    op_help_ = std::make_shared<W::Surface>();
    op_help_->SetPaintCallback(
        [this](Rendering::Renderer& r, const XER::UI::Layout::Rect& c,
               const XER::UI::Theme::Tokens& tokens) {
            const AE::AudioOp* op = AE::FindAudioOp(op_id_);
            if (op == nullptr) return;
            r.DrawText(op->label, {c.x, c.y, c.width, 16.0f},
                       {tokens.foreground, Theme::kFontBody, 600});
            r.DrawText(op->help,
                       {c.x, c.y + 18.0f, c.width, c.height - 18.0f},
                       {tokens.muted, Theme::kFontCaption});
        });
    process->Add(op_help_, {60.0f, 0.0f});
    op_params_ = LinearBox::Create(LinearBox::Direction::Vertical);
    op_params_->SetSpacing(2.0f);
    process->Add(op_params_, {});
    learn_btn_ = MakeButton(nullptr, "Learn noise from selection",
                            "Store the selected noise as the profile",
                            [this] { LearnNoise(); });
    learn_btn_->SetStyle(W::ButtonStyle::Secondary);
    process->Add(learn_btn_, {28.0f, 0.0f});
    auto actions = LinearBox::Create(LinearBox::Direction::Horizontal);
    actions->SetSpacing(6.0f);
    preview_btn_ = MakeButton(
        nullptr, "Preview", "Hear the first seconds without changing them",
        [this] { PreviewOp(op_id_, PanelParams()); });
    preview_btn_->SetStyle(W::ButtonStyle::Secondary);
    apply_btn_ = MakeButton(nullptr, "Apply",
                            "Apply to the selection, or to the whole file",
                            [this] { RunOp(op_id_, PanelParams()); });
    apply_btn_->SetStyle(W::ButtonStyle::Primary);
    actions->Add(preview_btn_, {0.0f, 1.0f});
    actions->Add(apply_btn_, {0.0f, 1.0f});
    process->Add(actions, {28.0f, 0.0f});
    dock_->AddTab("Process", "Effects, level, time and repair", process);

    analysis_surface_ = std::make_shared<W::Surface>();
    analysis_surface_->SetPaintCallback(
        [this](Rendering::Renderer& r, const XER::UI::Layout::Rect& c,
               const XER::UI::Theme::Tokens& tokens) {
            PaintAnalysis(r, c, tokens);
        });
    dock_->AddTab("Analyze", "Loudness, peaks and spectrum",
                  analysis_surface_);

    history_panel_ = HistoryPanel::Create();
    HistoryPanel::Hooks hh;
    hh.on_undo_steps = [this](int n) {
        while (n-- > 0 && doc_->Undo()) {}
        AfterEdit();
    };
    hh.on_redo_steps = [this](int n) {
        while (n-- > 0 && doc_->Redo()) {}
        AfterEdit();
    };
    hh.on_status = [this](const std::string& s, bool e) { Status(s, e); };
    history_panel_->SetHooks(std::move(hh));
    dock_->AddTab("History", "Undo history", history_panel_);

    markers_panel_ = MarkersPanel::Create();
    MarkersPanel::Hooks mh;
    const auto frame_of = [this](double t) {
        return static_cast<std::int64_t>(
            std::llround(t * doc_->SampleRate()));
    };
    const auto index_at = [this, frame_of](double t) {
        const auto& all = doc_->Markers();
        std::size_t i = 0;
        while (i < all.size() && all[i].frame != frame_of(t)) ++i;
        return i;
    };
    mh.on_seek = [this, frame_of](double t) {
        wave_->SetSelection({});
        wave_->SetCursor(frame_of(t));
        wave_->EnsureVisible(frame_of(t));
        SyncChrome();
    };
    mh.on_add_marker = [this, frame_of](const Marker& m) {
        doc_->AddMarker(frame_of(m.time), m.name);
        AfterEdit();
    };
    mh.on_remove_marker = [this, index_at](double t) {
        doc_->RemoveMarker(index_at(t));
        AfterEdit();
    };
    mh.on_update_marker = [this, index_at, frame_of](double old,
                                                     const Marker& m) {
        doc_->RemoveMarker(index_at(old));
        doc_->AddMarker(frame_of(m.time), m.name);
        AfterEdit();
    };
    mh.playhead_seconds = [this] {
        return static_cast<double>(wave_->Cursor()) / doc_->SampleRate();
    };
    mh.format_timecode = [](double t) { return FormatClock(t); };
    mh.on_status = [this](const std::string& s, bool e) { Status(s, e); };
    markers_panel_->SetHooks(std::move(mh));
    dock_->AddTab("Markers", "Markers", markers_panel_);
    SelectOp("normalize_lufs");
}

void AudioWorkspace::SelectOp(const std::string& id) {
    const AE::AudioOp* op = AE::FindAudioOp(id);
    if (op == nullptr) return;
    op_id_ = id;
    if (op_tree_->GetSelectedId() != id) op_tree_->SetSelectedId(id);
    op_params_->Clear();
    param_getters_.clear();
    for (const AE::AudioOpParam& p : op->params) {
        auto row = LinearBox::Create(LinearBox::Direction::Horizontal);
        row->SetSpacing(8.0f);
        row->Add(std::make_shared<W::Label>(p.label, true), {96.0f, 0.0f});
        if (!p.options.empty()) {
            auto select = std::make_shared<W::Select>(
                p.options, static_cast<int>(p.value));
            param_getters_.push_back([select] {
                return static_cast<float>(
                    std::max(0, select->GetSelectedIndex()));
            });
            row->Add(select, {0.0f, 1.0f});
        } else {
            auto field = W::ScrubNumberField::Create();
            const float span = p.max - p.min;
            field->SetRange(p.min, p.max);
            field->SetStep(span <= 2.0f ? 0.01f
                           : span <= 60.0f ? 0.1f : 1.0f);
            field->SetFormat(span <= 2.0f    ? "%.2f"
                             : span <= 60.0f ? "%.1f" : "%.0f");
            if (!p.unit.empty()) field->SetUnit(" " + p.unit);
            field->SetValue(p.value);
            field->SetResetValue(p.value);
            param_getters_.push_back(
                [field] { return field->GetValue(); });
            row->Add(field, {0.0f, 1.0f});
        }
        op_params_->Add(row, {26.0f, 0.0f});
    }
    learn_btn_->SetVisible(id == "denoise");
    op_help_->Invalidate();
    RequestLayout();
    Invalidate();
}

std::vector<float> AudioWorkspace::PanelParams() const {
    std::vector<float> out;
    for (const auto& get : param_getters_) out.push_back(get());
    return out;
}

void AudioWorkspace::Status(const std::string& text, bool is_error) {
    if (hooks_.on_status) hooks_.on_status(text, is_error);
}

void AudioWorkspace::SyncChrome() {
    undo_btn_->SetEnabled(doc_->CanUndo());
    redo_btn_->SetEnabled(doc_->CanRedo());
    undo_btn_->SetTooltip(doc_->CanUndo()
                              ? "Undo " + doc_->UndoLabel() + " (Ctrl+Z)"
                              : "Nothing to undo");
    redo_btn_->SetTooltip(doc_->CanRedo()
                              ? "Redo " + doc_->RedoLabel() + " (Ctrl+Y)"
                              : "Nothing to redo");
    play_btn_->SetIcon(player_.Playing() ? "transport.pause"
                                         : "transport.play");
    record_btn_->SetChecked(recorder_.Recording());
    loop_btn_->SetChecked(loop_);
    for (int i = 0; i < 3; ++i) {
        const std::size_t k = static_cast<std::size_t>(i);
        mask_btns_[k]->SetChecked(static_cast<int>(mask_) == i);
        mask_btns_[k]->SetEnabled(doc_->Channels() == 2 || i == 0);
        view_btns_[k]->SetChecked(static_cast<int>(wave_->GetView()) == i);
    }
    apply_btn_->SetEnabled(!Busy() && doc_->Frames() > 0);
    preview_btn_->SetEnabled(!Busy() && doc_->Frames() > 0);

    const Range sel = wave_->Selection();
    const double rate = doc_->SampleRate();
    std::string info = doc_->Name() + (doc_->Dirty() ? " •" : "");
    char buf[96];
    std::snprintf(buf, sizeof(buf), "   %d Hz · %s · %s", doc_->SampleRate(),
                  doc_->Channels() == 1 ? "mono"
                  : doc_->Channels() == 2 ? "stereo" : "multichannel",
                  FormatClock(doc_->Seconds()).c_str());
    info += buf;
    if (!sel.Empty()) {
        info += "   selected " +
                FormatClock(static_cast<double>(sel.Length()) / rate);
    }
    info_label_->SetText(std::move(info));
    Invalidate();
}

void AudioWorkspace::AfterEdit() {
    wave_->DocumentEdited();
    std::vector<std::string> undo = doc_->HistoryLabels();
    std::vector<std::string> redo(
        undo.begin() + static_cast<std::ptrdiff_t>(doc_->HistoryCursor()),
        undo.end());
    undo.resize(doc_->HistoryCursor());
    std::reverse(undo.begin(), undo.end());   // newest first
    history_panel_->SetEntries(undo, redo);
    std::vector<Marker> markers;
    for (const AE::AudioMarker& m : doc_->Markers()) {
        Marker out;
        out.time = static_cast<double>(m.frame) / doc_->SampleRate();
        out.name = m.name;
        markers.push_back(std::move(out));
    }
    markers_panel_->SetMarkers(std::move(markers));
    SyncChrome();
}

// ---- files ----

void AudioWorkspace::GuardUnsaved(std::function<void()> proceed) {
    if (!doc_->Dirty() || doc_->Frames() == 0) {
        proceed();
        return;
    }
    auto text = std::make_shared<W::Label>(
        "\"" + doc_->Name() + "\" has unsaved changes.");
    auto dialog = W::Dialog::Create("Discard changes?", text, "Discard",
                                    "Cancel");
    std::weak_ptr<W::Dialog> weak = dialog;
    dialog->SetOnClosed([this, weak, proceed = std::move(proceed)] {
        const auto d = weak.lock();
        HideOverlay();
        if (d != nullptr && d->WasConfirmed()) proceed();
    });
    ShowOverlay(dialog);
}

void AudioWorkspace::NewDocument(AE::Pcm pcm, std::string name) {
    player_.Stop();
    if (pcm.ch.empty()) pcm = AE::Pcm::Silence(48000, 2, 0);
    wave_->SetDocument(nullptr);
    doc_ = std::make_unique<AE::AudioDocument>(std::move(pcm),
                                               std::move(name));
    mask_ = AE::ChannelMask::All;
    origin_clip_.clear();
    save_format_ = nullptr;
    wave_->SetDocument(doc_.get());
    AfterEdit();
}

void AudioWorkspace::OpenDialog() {
    GuardUnsaved([this] {
        const std::string path = PickOpenFile(
            "Open audio",
            {{"Audio and video",
              "*.wav;*.flac;*.mp3;*.m4a;*.aac;*.ogg;*.opus;*.wma;*.aiff;"
              "*.aif;*.mp4;*.mov;*.mkv;*.webm;*.avi;*.m4v"},
             {"All files", "*.*"}});
        if (!path.empty()) OpenPath(path);
    });
}

void AudioWorkspace::OpenPath(const std::string& path,
                              const std::string& clip_id,
                              double select_begin, double select_end) {
    auto pcm = std::make_shared<AE::Pcm>();
    StartJob(
        "Open " + Baseline(path),
        [pcm, path](const Lab::JobControl& job) {
            std::string error;
            const bool ok = AE::LoadAudio(
                path, pcm.get(),
                [&job](float f) {
                    job.ReportProgress(f);
                    return !job.ShouldCancel();
                },
                &error);
            if (!ok) job.Fail(error);
            return ok;
        },
        [this, pcm, path, clip_id, select_begin, select_end] {
            NewDocument(std::move(*pcm), Baseline(path));
            doc_->SetPath(path, Baseline(path));
            origin_clip_ = clip_id;
            if (select_end > select_begin) {
                const double rate = doc_->SampleRate();
                wave_->SetSelection({std::llround(select_begin * rate),
                                     std::llround(select_end * rate)});
                wave_->ZoomTo(wave_->Selection());
            }
            SyncChrome();
            Status("Opened " + Baseline(path));
        });
}

void AudioWorkspace::Save(bool choose_path) {
    if (doc_->Frames() == 0) {
        Status("There is no audio to save", true);
        return;
    }
    const AE::AudioFormat* format = save_format_;
    if (format == nullptr) format = AE::FormatForPath(doc_->Path());
    if (!choose_path && !doc_->Path().empty() && format != nullptr) {
        // Never narrow a 24-bit or float WAV to 16 bits behind the
        // user's back; an explicit export still can.
        if (save_format_ == nullptr &&
            std::string(format->codec) == "pcm_s16le") {
            format = &AE::AudioFormats()[1];
        }
        SaveTo(doc_->Path(), *format, save_kbps_);
        return;
    }
    int index = 2;   // WAV 24-bit
    const std::string stem = Path::ToUtf8(
        Path::FromUtf8(doc_->Name()).stem());
    std::string path = PickSaveFile("Export audio", SaveFilters(), stem,
                                    "wav", &index);
    if (path.empty()) return;
    const auto& formats = AE::AudioFormats();
    format = &formats[static_cast<std::size_t>(std::clamp(
        index - 1, 0, static_cast<int>(formats.size()) - 1))];
    const std::string ext = std::string(".") + format->extension;
    if (Path::ToUtf8(Path::FromUtf8(path).extension()) != ext) {
        path = Path::ToUtf8(Path::FromUtf8(path).replace_extension(ext));
    }
    SaveTo(path, *format, save_kbps_);
}

void AudioWorkspace::SaveTo(const std::string& path,
                            const AE::AudioFormat& format, int kbps) {
    const auto snapshot = doc_->Snapshot();
    const std::uint64_t revision = doc_->Revision();
    StartJob(
        "Save " + Baseline(path),
        [snapshot, path, &format, kbps](const Lab::JobControl& job) {
            std::string error;
            const bool ok =
                AE::SaveAudio(*snapshot, path, format, kbps, &error);
            if (!ok) job.Fail(error);
            return ok;
        },
        [this, path, revision, &format] {
            save_format_ = &format;
            doc_->SetPath(path, Baseline(path));
            if (doc_->Revision() == revision) doc_->MarkSaved();
            SyncChrome();
            Status("Saved " + Baseline(path));
        });
}

void AudioWorkspace::SendToTimeline() {
    if (doc_->Frames() == 0 || !hooks_.on_send_to_timeline) {
        Status("There is no audio to send", true);
        return;
    }
    const std::filesystem::path dir =
        DefaultShellPrefsPath().parent_path() / "audio_edits";
    const std::string stem = Path::ToUtf8(
        Path::FromUtf8(doc_->Name()).stem());
    std::filesystem::path file;
    std::error_code ec;
    for (int i = 1;; ++i) {
        file = dir / Path::FromUtf8(stem + "-edit" + std::to_string(i) +
                                    ".wav");
        if (!std::filesystem::exists(file, ec)) break;
    }
    const std::string path = Path::NormalizeUtf8Path(Path::ToUtf8(file));
    const auto snapshot = doc_->Snapshot();
    StartJob(
        "Render for the timeline",
        [snapshot, path](const Lab::JobControl& job) {
            std::string error;
            const bool ok = AE::SaveAudio(
                *snapshot, path, AE::AudioFormats()[1], 0, &error);
            if (!ok) job.Fail(error);
            return ok;
        },
        [this, path] {
            hooks_.on_send_to_timeline(path, origin_clip_);
        });
}

bool AudioWorkspace::IsDirty() const {
    return doc_->Dirty() && doc_->Frames() > 0;
}

// ---- editing ----

Range AudioWorkspace::Target() const {
    const Range sel = wave_->Selection();
    return sel.Empty() ? Range{0, doc_->Frames()} : sel;
}

void AudioWorkspace::Copy() {
    const Range sel = wave_->Selection();
    if (sel.Empty()) {
        Status("Select something to copy", true);
        return;
    }
    clipboard_ = AE::Slice(doc_->Data(), sel);
    if (mask_ != AE::ChannelMask::All && clipboard_.Channels() == 2) {
        clipboard_.ch = {std::move(
            clipboard_.ch[mask_ == AE::ChannelMask::Left ? 0 : 1])};
    }
    Status("Copied " + FormatClock(clipboard_.Seconds()));
}

void AudioWorkspace::Cut() {
    if (wave_->Selection().Empty()) {
        Status("Select something to cut", true);
        return;
    }
    Copy();
    Delete();
}

void AudioWorkspace::Delete() {
    const Range sel = wave_->Selection();
    // One channel can't get shorter than the other, so it is silenced.
    const bool ok = mask_ == AE::ChannelMask::All
                        ? doc_->Delete(sel)
                        : doc_->Silence(sel, mask_);
    if (!ok) {
        Status("Select something to delete", true);
        return;
    }
    if (mask_ == AE::ChannelMask::All) {
        wave_->SetSelection({});
        wave_->SetCursor(sel.begin);
    }
    AfterEdit();
}

void AudioWorkspace::Paste() {
    if (clipboard_.Frames() == 0) {
        Status("The audio clipboard is empty", true);
        return;
    }
    if (doc_->Frames() == 0) {
        NewDocument(clipboard_, "Untitled");
        return;
    }
    const Range sel = wave_->Selection();
    const Range over = sel.Empty() ? Range{wave_->Cursor(), wave_->Cursor()}
                                   : sel;
    const std::int64_t before = doc_->Frames();
    if (!doc_->Paste(over, clipboard_)) {
        Status("Paste failed", true);
        return;
    }
    const std::int64_t added = doc_->Frames() - before + over.Length();
    AfterEdit();
    wave_->SetSelection({over.begin, over.begin + added});
    SyncChrome();
}

void AudioWorkspace::Trim() {
    if (!doc_->Trim(wave_->Selection())) {
        Status("Select the part to keep", true);
        return;
    }
    wave_->SetSelection({});
    wave_->SetCursor(0);
    AfterEdit();
    wave_->ZoomFit();
}

void AudioWorkspace::SilenceSelection() {
    if (!doc_->Silence(wave_->Selection(), mask_)) {
        Status("Select something to silence", true);
        return;
    }
    AfterEdit();
}

void AudioWorkspace::SelectAll() {
    wave_->SetSelection({0, doc_->Frames()});
    SyncChrome();
}

void AudioWorkspace::Undo() {
    const std::string label = doc_->UndoLabel();
    Status(doc_->Undo() ? "Undo " + label : "Nothing to undo");
    AfterEdit();
}

void AudioWorkspace::Redo() {
    const std::string label = doc_->RedoLabel();
    Status(doc_->Redo() ? "Redo " + label : "Nothing to redo");
    AfterEdit();
}

void AudioWorkspace::AddMarker() {
    if (doc_->Frames() == 0) return;
    const std::int64_t at = player_.Playing() && preview_base_ < 0
                                ? player_.Position() : wave_->Cursor();
    doc_->AddMarker(at, "Marker " +
                            std::to_string(doc_->Markers().size() + 1));
    AfterEdit();
}

void AudioWorkspace::SetChannelMask(AE::ChannelMask mask) {
    mask_ = doc_->Channels() == 2 ? mask : AE::ChannelMask::All;
    SyncChrome();
}

void AudioWorkspace::RunOp(const std::string& id,
                           const std::vector<float>& params) {
    const AE::AudioOp* op = AE::FindAudioOp(id);
    if (op == nullptr || doc_->Frames() == 0) {
        Status("Open some audio first", true);
        return;
    }
    const bool had_selection = !wave_->Selection().Empty();
    const Range range = Target();
    const std::uint64_t revision = doc_->Revision();
    auto part = std::make_shared<AE::Pcm>(
        AE::Slice(doc_->Data(), range));
    StartJob(
        op->label,
        [part, op, params, mask = mask_,
         noise = noise_](const Lab::JobControl& job) {
            std::string error;
            const bool ok = AE::AudioDocument::ProcessPart(
                *part, mask,
                [&](AE::Pcm& p, std::string* e) {
                    return op->run(p, params, {&noise}, e);
                },
                &error);
            if (!ok) job.Fail(error);
            return ok;
        },
        [this, part, op, range, revision, had_selection] {
            if (doc_->Revision() != revision) {
                Status(op->label + ": the audio changed meanwhile, "
                                   "apply it again", true);
                return;
            }
            const std::int64_t n = part->Frames();
            doc_->Replace(op->label, range, std::move(*part));
            AfterEdit();
            if (had_selection) {
                wave_->SetSelection({range.begin, range.begin + n});
            }
            SyncChrome();
            Status(op->label + " applied");
        });
}

void AudioWorkspace::PreviewOp(const std::string& id,
                               const std::vector<float>& params) {
    const AE::AudioOp* op = AE::FindAudioOp(id);
    if (op == nullptr || doc_->Frames() == 0) return;
    Range range = Target();
    range.end = std::min(
        range.end,
        range.begin + static_cast<std::int64_t>(kPreviewSeconds *
                                                doc_->SampleRate()));
    auto part = std::make_shared<AE::Pcm>(
        AE::Slice(doc_->Data(), range));
    StartJob(
        "Preview " + op->label,
        [part, op, params, mask = mask_,
         noise = noise_](const Lab::JobControl& job) {
            std::string error;
            const bool ok = AE::AudioDocument::ProcessPart(
                *part, mask,
                [&](AE::Pcm& p, std::string* e) {
                    return op->run(p, params, {&noise}, e);
                },
                &error);
            if (!ok) job.Fail(error);
            return ok;
        },
        [this, part, range, op] {
            PlayRange(part, {0, part->Frames()}, true);
            preview_base_ = range.begin;
            Status("Previewing " + op->label);
        });
}

void AudioWorkspace::LearnNoise() {
    std::string error;
    if (!AE::LearnNoise(AE::Slice(doc_->Data(), wave_->Selection()),
                        &noise_, &error)) {
        Status("Learn noise: " + error, true);
        return;
    }
    Status("Noise profile learned — select what to clean and apply");
}

// ---- transport ----

void AudioWorkspace::PlayRange(std::shared_ptr<const AE::Pcm> pcm,
                               Range range, bool preview) {
    preview_base_ = preview ? 0 : -1;
    player_.Play(std::move(pcm), range, loop_ && !preview);
    was_playing_ = player_.Playing();
    SyncChrome();
}

void AudioWorkspace::TogglePlay() {
    if (recorder_.Recording()) {
        ToggleRecord(false);
        return;
    }
    if (player_.Playing()) {
        const std::int64_t at = player_.Position();
        const bool preview = preview_base_ >= 0;
        player_.Stop();
        if (!preview && wave_->Selection().Empty()) wave_->SetCursor(at);
        return;
    }
    if (doc_->Frames() == 0) return;
    Range range = wave_->Selection();
    if (range.Empty()) {
        const std::int64_t from =
            wave_->Cursor() >= doc_->Frames() ? 0 : wave_->Cursor();
        range = {from, doc_->Frames()};
    }
    PlayRange(doc_->Snapshot(), range, false);
}

void AudioWorkspace::StopTransport() {
    if (recorder_.Recording()) ToggleRecord(false);
    player_.Stop();
}

void AudioWorkspace::ToggleRecord(bool loopback) {
    if (!recorder_.Recording()) {
        player_.Stop();
        std::string error;
        if (!recorder_.Start(loopback, &error)) {
            Status("Recording failed: " + error, true);
        } else {
            Status(loopback ? "Recording what the computer plays"
                            : "Recording");
        }
        SyncChrome();
        return;
    }
    AE::Pcm take = recorder_.Stop();
    if (take.Frames() == 0) {
        Status("Nothing was recorded", true);
        SyncChrome();
        return;
    }
    const double seconds = take.Seconds();
    if (doc_->Frames() == 0) {
        const int rate = take.sample_rate, channels = take.Channels();
        NewDocument(AE::Pcm::Silence(rate, channels, 0), "Recording");
        doc_->Replace("Record", {0, 0}, std::move(take));
    } else {
        const Range sel = wave_->Selection();
        doc_->Paste(sel.Empty() ? Range{wave_->Cursor(), wave_->Cursor()}
                                : sel,
                    std::move(take), "Record");
    }
    AfterEdit();
    wave_->ZoomFit();
    Status("Recorded " + FormatClock(seconds));
}

// ---- jobs ----

void AudioWorkspace::StartJob(const std::string& label,
                              Lab::AsyncOp::Work work,
                              std::function<void()> done) {
    if (Busy()) {
        Status("Still working on: " + job_label_, true);
        return;
    }
    job_label_ = label;
    on_job_done_ = std::move(done);
    if (!job_.Start(std::move(work))) {
        on_job_done_ = nullptr;
        Status(label + " could not start", true);
        return;
    }
    Status(label + "…");
    SyncChrome();
}

void AudioWorkspace::FlushJobs() {
    job_.Wait();
    Tick(0.0);
}

void AudioWorkspace::Tick(double dt_seconds) {
    bool ok = false, cancelled = false;
    std::string error;
    if (job_.PopResult(&ok, &cancelled, &error)) {
        const auto done = std::exchange(on_job_done_, nullptr);
        if (ok && !cancelled) {
            done();
        } else {
            Status(cancelled ? job_label_ + " cancelled"
                             : job_label_ + ": " + error,
                   !cancelled);
        }
        SyncChrome();
    } else if (Busy() && job_.Progress() > 0.0f) {
        Status(job_label_ + "… " +
               std::to_string(static_cast<int>(job_.Progress() * 100.0f)) +
               " %");
    }

    const bool playing = player_.Playing();
    AE::PeakLevels levels = player_.Levels();
    double clock = static_cast<double>(wave_->Cursor()) / doc_->SampleRate();
    if (playing) {
        const std::int64_t at =
            player_.Position() + std::max<std::int64_t>(0, preview_base_);
        wave_->SetPlayhead(at);
        if (preview_base_ < 0) wave_->EnsureVisible(at);
        clock = static_cast<double>(at) / doc_->SampleRate();
    } else if (recorder_.Recording()) {
        levels = recorder_.Levels();
        clock = recorder_.Seconds();
    }
    if (was_playing_ && !playing) {
        wave_->SetPlayhead(-1);
        const std::string device = player_.TakeError();
        if (!device.empty()) Status("Playback: " + device, true);
        SyncChrome();
    }
    was_playing_ = playing;
    meter_->SetLevels(std::vector<W::LevelMeter::ChannelLevels>{
        {ToDb(levels.left), ToDb(levels.left)},
        {ToDb(levels.right), ToDb(levels.right)}});
    const std::string text = FormatClock(clock);
    if (time_label_->GetText() != text) time_label_->SetText(text);
    PumpAnalysis(dt_seconds);
}

// ---- analysis ----

void AudioWorkspace::PumpAnalysis(double dt_seconds) {
    bool ok = false;
    if (analysis_job_.PopResult(&ok, nullptr, nullptr)) {
        if (ok) analysis_ = analysis_pending_;
        analysis_surface_->Invalidate();
    }
    if (dock_->ActiveIndex() != kTabAnalyze || doc_->Frames() == 0) return;
    const Range r = Target();
    const std::uint64_t key = doc_->Revision() * 1000003u ^
                              static_cast<std::uint64_t>(r.begin) * 31u ^
                              static_cast<std::uint64_t>(r.end);
    if (key != analysis_wanted_) {
        analysis_wanted_ = key;
        analysis_idle_ = 0.0;
        return;
    }
    // Wait until a drag settles before measuring.
    analysis_idle_ += dt_seconds;
    if (key == analysis_key_ || analysis_idle_ < 0.25 ||
        analysis_job_.IsRunning()) {
        return;
    }
    auto result = std::make_shared<Analysis>();
    const auto snapshot = doc_->Snapshot();
    if (analysis_job_.Start([result, snapshot, r](const Lab::JobControl&) {
            const AE::Pcm part = AE::Slice(*snapshot, r);
            result->stats = AE::Measure(part);
            result->spectrum = AE::AverageSpectrum(part, kSpectrumFft);
            result->sample_rate = part.sample_rate;
            return true;
        })) {
        analysis_key_ = key;
        analysis_pending_ = result;
    }
}

void AudioWorkspace::PaintAnalysis(Rendering::Renderer& r,
                                   const XER::UI::Layout::Rect& c,
                                   const XER::UI::Theme::Tokens& tokens) {
    const float pad = Theme::kSpaceMd;
    float y = c.y + pad;
    const Rendering::TextStyle muted{tokens.muted, Theme::kFontCaption};
    if (analysis_ == nullptr || doc_->Frames() == 0) {
        r.DrawText(doc_->Frames() == 0 ? "Open some audio to measure it"
                                       : "Measuring…",
                   {c.x + pad, y, c.width - pad * 2, 16.0f}, muted);
        return;
    }
    const AE::LevelStats& s = analysis_->stats;
    const auto fmt = [](double v, const char* unit) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.1f %s", v, unit);
        return std::string(buf);
    };
    r.DrawText(wave_->Selection().Empty() ? "Whole file" : "Selection",
               {c.x + pad, y, c.width - pad * 2, 16.0f}, muted);
    y += 22.0f;
    const std::pair<const char*, std::string> rows[] = {
        {"Integrated loudness", fmt(s.integrated_lufs, "LUFS")},
        {"Short-term max", fmt(s.short_term_lufs, "LUFS")},
        {"Momentary max", fmt(s.momentary_lufs, "LUFS")},
        {"True peak", fmt(s.true_peak_db, "dBTP")},
        {"Sample peak", fmt(s.sample_peak_db, "dBFS")},
        {"RMS", fmt(s.rms_db, "dBFS")},
        {"DC offset", fmt(s.dc_offset * 100.0, "%")},
        {"Clipped samples", std::to_string(s.clipped_samples)},
    };
    for (const auto& [name, value] : rows) {
        const bool bad =
            (std::string_view(name) == "Clipped samples" &&
             s.clipped_samples > 0) ||
            (std::string_view(name) == "True peak" && s.true_peak_db > 0.0);
        r.DrawText(name, {c.x + pad, y, c.width * 0.55f, 16.0f}, muted);
        const Rendering::TextStyle style{
            bad ? tokens.danger : tokens.foreground, Theme::kFontBody, 600};
        const float w = r.MeasureText(value, style).width;
        r.DrawText(value,
                   {c.Right() - pad - w - 2.0f, y - 1.0f, w + 2.0f, 18.0f},
                   style);
        y += 22.0f;
    }

    // Averaged spectrum, 20 Hz .. Nyquist on a log axis.
    y += 8.0f;
    const XER::UI::Layout::Rect plot{
        c.x + pad, y, c.width - pad * 2,
        std::clamp(c.Bottom() - y - 30.0f, 0.0f, 220.0f)};
    if (plot.height < 40.0f) return;
    r.FillRect(plot, tokens.background, 4.0f);
    const double nyquist = analysis_->sample_rate / 2.0;
    const double ratio = std::log(nyquist / 20.0);
    const auto x_of = [&](double hz) {
        return plot.x + plot.width * static_cast<float>(
                                         std::log(hz / 20.0) / ratio);
    };
    const auto y_of = [&](double db) {
        return plot.y + plot.height * static_cast<float>(std::clamp(
                                          -db / 110.0, 0.0, 1.0));
    };
    for (const auto& [hz, label] :
         {std::pair{100.0, "100"}, {1000.0, "1k"}, {10000.0, "10k"}}) {
        const float x = x_of(hz);
        r.DrawLine({x, plot.y}, {x, plot.Bottom()}, tokens.border, 1.0f);
        r.DrawText(label, {x + 3.0f, plot.Bottom() + 2.0f, 40.0f, 14.0f},
                   muted);
    }
    for (const double db : {-30.0, -60.0, -90.0}) {
        r.DrawLine({plot.x, y_of(db)}, {plot.Right(), y_of(db)},
                   tokens.border, 1.0f);
    }
    const auto& bins = analysis_->spectrum;
    XER::UI::Layout::Point last{plot.x, plot.Bottom()};
    for (int px = 0; px < static_cast<int>(plot.width); ++px) {
        const double hz0 = 20.0 * std::exp(ratio * px / plot.width);
        const double hz1 = 20.0 * std::exp(ratio * (px + 1) / plot.width);
        const std::size_t a = std::min<std::size_t>(
            static_cast<std::size_t>(hz0 / nyquist * (bins.size() - 1)),
            bins.size() - 1);
        const std::size_t b = std::min<std::size_t>(
            static_cast<std::size_t>(hz1 / nyquist * (bins.size() - 1)),
            bins.size() - 1);
        float db = bins[a];
        for (std::size_t k = a; k <= b; ++k) db = std::max(db, bins[k]);
        const XER::UI::Layout::Point p{plot.x + static_cast<float>(px),
                                       y_of(db)};
        if (px > 0) r.DrawLine(last, p, tokens.waveform, 1.5f);
        last = p;
    }
}

// ---- widget ----

void AudioWorkspace::ShowContextMenu(XER::UI::Layout::Point at) {
    const bool sel = !wave_->Selection().Empty();
    const bool audio = doc_->Frames() > 0;
    std::vector<W::ContextMenu::Item> items = {
        {"Cut", [this] { Cut(); }, sel, false, false, "Ctrl+X"},
        {"Copy", [this] { Copy(); }, sel, false, false, "Ctrl+C"},
        {"Paste", [this] { Paste(); }, clipboard_.Frames() > 0, false,
         false, "Ctrl+V"},
        {"Delete", [this] { Delete(); }, sel, false, false, "Del"},
        {"Keep only the selection", [this] { Trim(); }, sel, true, false,
         "Ctrl+T"},
        {"Silence", [this] { SilenceSelection(); }, sel},
        {"Fade in", [this] { RunOp("fade_in", {1.0f}); }, sel, true},
        {"Fade out", [this] { RunOp("fade_out", {1.0f}); }, sel},
        {"Learn noise profile", [this] { LearnNoise(); }, sel, true},
        {"Add marker", [this] { AddMarker(); }, audio, false, false, "M"},
        {"Select all", [this] { SelectAll(); }, audio, true, false,
         "Ctrl+A"},
    };
    auto menu = W::ContextMenu::Create(std::move(items));
    menu->SetAnchor(at);
    ShowOverlay(menu);
}

void AudioWorkspace::Render(Rendering::Renderer& renderer,
                            const XER::UI::Theme::Tokens& tokens) {
    const auto b = GetBounds();
    renderer.FillRect(b, tokens.panel, 0.0f);
    renderer.DrawLine({b.x, b.y + kTopBarH - 0.5f},
                      {b.Right(), b.y + kTopBarH - 0.5f}, tokens.border,
                      1.0f);
}

void AudioWorkspace::Layout(const XER::UI::Layout::Rect& bounds) {
    SetBounds(bounds);
    const auto place = [this](W::Widget& w,
                              const XER::UI::Layout::Rect& r) {
        w.Layout(r, CachedLayoutTokens());
        w.SetBounds(r);
    };
    const float dock_w = std::min(kDockW, bounds.width * 0.4f);
    const float top = bounds.y + kTopBarH;
    const float h = std::max(0.0f, bounds.height - kTopBarH);
    const float wave_w = std::max(0.0f, bounds.width - dock_w - kMeterW);
    place(*top_bar_, {bounds.x, bounds.y, bounds.width, kTopBarH});
    place(*wave_, {bounds.x, top, wave_w, h});
    place(*meter_, {bounds.x + wave_w + 2.0f, top + 4.0f, kMeterW - 4.0f,
                    std::max(0.0f, h - 8.0f)});
    place(*dock_, {bounds.Right() - dock_w, top, dock_w, h});
}

bool AudioWorkspace::HandleEvent(const W::Event& event) {
    using Type = W::Event::Type;
    using Key = W::KeyCode;
    if (event.type == Type::FileDrop) {
        const std::string path = event.text.substr(
            0, event.text.find('\n'));
        GuardUnsaved([this, path] {
            OpenPath(Path::NormalizeUtf8Path(path));
        });
        return true;
    }
    if (event.type == Type::TextInput && !event.is_ctrl && !event.is_alt) {
        const std::string& t = event.text;
        if (t == "m" || t == "M") AddMarker();
        else if (t == "r" || t == "R") ToggleRecord(false);
        else if (t == "l" || t == "L") { loop_ = !loop_; SyncChrome(); }
        else if (t == "+" || t == "=") wave_->ZoomBy(2.0f);
        else if (t == "-") wave_->ZoomBy(0.5f);
        else if (t == "f" || t == "F") wave_->ZoomFit();
        else if (t == "z" || t == "Z") wave_->ZoomTo(wave_->Selection());
        else return false;
        return true;
    }
    if (event.type != Type::KeyDown) return false;
    if (event.is_ctrl) {
        switch (event.key) {
            case Key::Z: event.is_shift ? Redo() : Undo(); return true;
            case Key::Y: Redo(); return true;
            case Key::X: Cut(); return true;
            case Key::C: Copy(); return true;
            case Key::V: Paste(); return true;
            case Key::A: SelectAll(); return true;
            case Key::T: Trim(); return true;
            case Key::S: Save(event.is_shift); return true;
            case Key::O: OpenDialog(); return true;
            case Key::N:
                GuardUnsaved([this] { NewDocument(); });
                return true;
            default: return false;
        }
    }
    const auto move_to = [this, &event](std::int64_t frame) {
        const std::int64_t from = wave_->Cursor();
        if (event.is_shift) {
            wave_->SetSelection({std::min(from, frame),
                                 std::max(from, frame)});
        } else {
            wave_->SetSelection({});
            wave_->SetCursor(frame);
        }
        wave_->EnsureVisible(frame);
        SyncChrome();
    };
    const std::int64_t nudge = std::max<std::int64_t>(
        1, std::llround(wave_->FramesPerPixel() * 10.0));
    switch (event.key) {
        case Key::Space: TogglePlay(); return true;
        case Key::Delete:
        case Key::Backspace: Delete(); return true;
        case Key::Home: move_to(0); return true;
        case Key::End: move_to(doc_->Frames()); return true;
        case Key::ArrowLeft: move_to(wave_->Cursor() - nudge); return true;
        case Key::ArrowRight: move_to(wave_->Cursor() + nudge); return true;
        case Key::Escape:
            if (Busy()) job_.RequestCancel();
            wave_->SetSelection({});
            SyncChrome();
            return true;
        default: return false;
    }
}

}  // namespace XER::VideoEditor::Ui2
