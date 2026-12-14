// AudioPlayerGUI.exe — dark-themed audio player on the XER widget kit.
//
// A single window composed from src/ui widgets: waveform with playback
// progress, spectrum analyzer and VU meter fed from a real-time tap on
// the output stream, transport cluster, volume knob, playlist, and a
// playback-speed pill. Audio runs through Content::Audio::AudioPlayer
// (WASAPI); decoding through Audio::Core::AudioSourceLoader.
//
// Usage: AudioPlayerGUI.exe [audio_file]
// Keys: Space play/pause, Left/Right seek 5s, Up/Down volume, N/P
// next/previous track, O open file.

#include <algorithm>
#include <sstream>
#include <cstring>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include "dsp_algorithms/dsp_biquad_processor.h"
#include "audio_core/audio_source_loader.h"
#include "content/audio/audio_player.h"
#include "core/application.h"
#include "platform/windows/os_integration.h"
#include "rendering/renderer.h"
#include "core/window.h"
#include "widgets/button.h"
#include "widgets/knob.h"
#include "widgets/label.h"
#include "widgets/playback_speed.h"
#include "widgets/slider.h"
#include "widgets/spectrum_analyzer.h"
#include "widgets/vu_meter.h"
#include "widgets/waveform_widget.h"
#include "widgets/widget.h"
#include "widgets/widget_tree.h"

namespace {

using namespace XER::UI;
namespace fs = std::filesystem;

constexpr int kSampleRate = 44100;

// ---------------------------------------------------------------------------
// Lock-free-ish audio tap: the audio thread copies each block in, the UI
// thread copies whatever is current out. Tearing is irrelevant for a
// spectrum/level visualization and neither side ever blocks the other.
struct AudioTap {
    static constexpr size_t kCapacity = 4096;
    std::vector<float> samples{kCapacity, 0.0f};
    std::atomic<size_t> count{0};
    std::atomic<uint64_t> generation{0};

    void Write(const std::vector<float>& block) {
        const size_t n = std::min(block.size(), kCapacity);
        // Downmix stereo pairs to mono for the analyzer.
        for (size_t i = 0; i + 1 < n; i += 2) {
            samples[i / 2] = (block[i] + block[i + 1]) * 0.5f;
        }
        count.store(n / 2, std::memory_order_release);
        generation.fetch_add(1, std::memory_order_release);
    }

    size_t Read(std::vector<float>& out, uint64_t* gen) {
        const size_t n = count.load(std::memory_order_acquire);
        out.assign(samples.begin(), samples.begin() + n);
        if (gen) *gen = generation.load(std::memory_order_acquire);
        return n;
    }
};

// ---------------------------------------------------------------------------
// Session persistence: volume/repeat/shuffle in
// %APPDATA%/XERPlayer/settings.ini — desktop-citizen state.
inline std::string SettingsPath() {
    wchar_t* roaming = nullptr;
    std::wstring dir = L".";
    if (SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr,
                             &roaming) == S_OK && roaming != nullptr) {
        dir = roaming;
        CoTaskMemFree(roaming);
    }
    dir += L"\XERPlayer";
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring full = dir + L"\settings.ini";
    return std::string(full.begin(), full.end());
}

inline void SaveSettings(float volume, int repeat, bool shuffle) {
    std::ofstream out(SettingsPath(), std::ios::trunc);
    out << "volume=" << volume << "\n";
    out << "repeat=" << repeat << "\n";
    out << "shuffle=" << (shuffle ? 1 : 0) << "\n";
}

inline void LoadSettings(float* volume, int* repeat, bool* shuffle) {
    std::ifstream in(SettingsPath());
    std::string line;
    while (std::getline(in, line)) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        try {
            if (key == "volume") *volume = std::stof(value);
            if (key == "repeat") *repeat = std::stoi(value);
            if (key == "shuffle") *shuffle = value == "1";
        } catch (...) {
            // A corrupt line never blocks startup — defaults win.
        }
    }
}

// ---------------------------------------------------------------------------
// Playlist listbox: rows of track names, click selects, hover wash.
class Playlist final : public Widgets::Widget {
public:
    void SetRows(std::vector<std::string> rows) {
        rows_ = std::move(rows);
        Invalidate();
    }
    int Count() const { return static_cast<int>(rows_.size()); }
    void SetSelected(int index) {
        selected_ = index;
        Invalidate();
    }
    int Selected() const { return selected_; }
    void SetOnSelect(std::function<void(int)> cb) {
        on_select_ = std::move(cb);
    }

    // Rows scroll with the wheel; the offset lives in rows, not pixels,
    // because the row height is fixed — scroll arithmetic stays exact.
    void ScrollBy(int rows) {
        const int max_offset =
            std::max(0, static_cast<int>(rows_.size()) - VisibleRows());
        scroll_ = std::clamp(scroll_ + rows, 0, max_offset);
        Invalidate();
    }
    void EnsureVisible(int index) {
        if (index < scroll_) {
            scroll_ = index;
        } else if (index >= scroll_ + VisibleRows()) {
            scroll_ = index - VisibleRows() + 1;
        }
        Invalidate();
    }
    int VisibleRows() const {
        return std::max(1, static_cast<int>((GetBounds().height - 12.0f) / 30.0f));
    }

    void Render(Rendering::Renderer& renderer,
                const Theme::Tokens& tokens) override {
        const auto b = GetBounds();
        renderer.FillRect(b, tokens.input, tokens.radius_medium);
        renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);
        renderer.PushClip(b);
        const float row_h = 30.0f;
        for (int i = scroll_; i < static_cast<int>(rows_.size()); ++i) {
            const float ry = b.y + 6.0f +
                             static_cast<float>(i - scroll_) * row_h;
            if (ry + row_h > b.Bottom()) break;
            const Layout::Rect row{b.x + 4.0f, ry, b.width - 8.0f, row_h};
            if (i == selected_) {
                renderer.FillRect(row, tokens.secondary,
                                  tokens.radius_small);
            } else if (i == hovered_) {
                renderer.FillRect(row, tokens.hover, tokens.radius_small);
            }
            Rendering::TextStyle style;
            style.size = 12.0f;
            style.weight = i == selected_ ? 600 : 400;
            style.color =
                i == selected_ ? tokens.accent : tokens.foreground;
            // Track number prefix — the playlist convention.
            char num[8];
            std::snprintf(num, sizeof(num), "%02d", i + 1);
            Rendering::TextStyle num_style;
            num_style.size = 10.5f;
            num_style.color = tokens.muted;
            renderer.DrawText(num, {row.x + 8.0f, ry + 8.0f, 20.0f, 14.0f},
                              num_style);
            renderer.DrawText(rows_[i],
                              {row.x + 32.0f, ry + 7.0f, row.width - 40.0f,
                               row_h - 10.0f},
                              style);
        }
        if (rows_.empty()) {
            Rendering::TextStyle empty;
            empty.size = 11.5f;
            empty.color = tokens.muted;
            renderer.DrawText("Drop audio files here, or press O",
                              {b.x + 12.0f, b.y + 14.0f, b.width - 24.0f,
                               60.0f},
                              empty);
        }
        renderer.PopClip();
    }

    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widgets::Widget::Layout;

    bool HandleEvent(const XER::UI::Widgets::Event& event) override {
        const auto b = GetBounds();
        if (event.type == XER::UI::Widgets::Event::Type::MouseWheel &&
            b.Contains(event.position)) {
            // Negative wheel delta scrolls up (content moves down).
            ScrollBy(event.wheel_delta < 0 ? 3 : -3);
            return true;
        }
        if (event.type == XER::UI::Widgets::Event::Type::MouseMove) {
            const int row = scroll_ +
                static_cast<int>((event.position.y - b.y - 6.0f) / 30.0f);
            const int hover =
                row >= 0 && row < static_cast<int>(rows_.size()) ? row : -1;
            if (hover != hovered_) {
                hovered_ = hover;
                Invalidate();
            }
            return hovered_ >= 0;
        }
        if (event.type == XER::UI::Widgets::Event::Type::Click &&
            b.Contains(event.position)) {
            const int row = scroll_ +
                static_cast<int>((event.position.y - b.y - 6.0f) / 30.0f);
            if (row >= 0 && row < static_cast<int>(rows_.size())) {
                if (on_select_) on_select_(row);
                return true;
            }
        }
        return false;
    }

    Layout::Size GetMinSize() const override { return {160.0f, 80.0f}; }
    Layout::Size GetPreferredSize() const override {
        return {230.0f, 320.0f};
    }
    Layout::Size GetMaxSize() const override {
        return {100000.0f, 100000.0f};
    }

private:
    std::vector<std::string> rows_;
    int selected_ = -1;
    int hovered_ = -1;
    int scroll_ = 0;
    std::function<void(int)> on_select_;
};

} // namespace

// ---------------------------------------------------------------------------
// 3-band tone control on project RBJ biquads: low shelf 200Hz, peaking
// 1kHz, high shelf 8kHz — the classic hi-fi tone stack frequencies.
struct EqState {
    // Two channels x three bands, owned ahead of time — the audio
    // thread never allocates.
    std::unique_ptr<XER::Audio::DSP::BiquadProcessor> chains[2][3];
    std::atomic<float> low_db{0.0f};
    std::atomic<float> mid_db{0.0f};
    std::atomic<float> high_db{0.0f};
    // Applied-gain cache: reconfigure only when a knob actually moved.
    float applied_low = 0.0f;
    float applied_mid = 0.0f;
    float applied_high = 0.0f;
};

inline void ConfigureEq(EqState& eq, float low_db, float mid_db,
                        float high_db) {
    using XER::Audio::DSP::BiquadType;
    for (auto& channel_chain : eq.chains) {
        channel_chain[0]->Configure(BiquadType::LowShelf,
                                    static_cast<float>(kSampleRate),
                                    200.0f, 0.707f, low_db);
        channel_chain[1]->Configure(BiquadType::Peaking,
                                    static_cast<float>(kSampleRate),
                                    1000.0f, 1.0f, mid_db);
        channel_chain[2]->Configure(BiquadType::HighShelf,
                                    static_cast<float>(kSampleRate),
                                    8000.0f, 0.707f, high_db);
    }
    eq.applied_low = low_db;
    eq.applied_mid = mid_db;
    eq.applied_high = high_db;
}

inline void ApplyEq(EqState& eq, std::vector<float>& block) {
    const float low = eq.low_db.load(std::memory_order_relaxed);
    const float mid = eq.mid_db.load(std::memory_order_relaxed);
    const float high = eq.high_db.load(std::memory_order_relaxed);
    if (low != eq.applied_low || mid != eq.applied_mid ||
        high != eq.applied_high) {
        ConfigureEq(eq, low, mid, high);
    }
    // Bypass at flat: the chain at 0dB is transparent mathematically,
    // but skipping it costs nothing and keeps the flat path bit-exact.
    if (low == 0.0f && mid == 0.0f && high == 0.0f) return;
    const size_t frames = block.size() / 2;
    for (size_t f = 0; f < frames; ++f) {
        for (int c = 0; c < 2; ++c) {
            float s = block[f * 2 + c];
            for (auto& biquad : eq.chains[c]) {
                s = biquad->ProcessSample(s);
            }
            block[f * 2 + c] = s;
        }
    }
}

// ---------------------------------------------------------------------------
// Root panel: owns the layout, the player and the widget wiring.
class PlayerPanel final : public Widgets::Widget {
public:
    explicit PlayerPanel(HWND hwnd) : hwnd_(hwnd) {
        using namespace Widgets;

        // EQ state must exist before any knob wiring below.
        eq_ = std::make_shared<EqState>();

        title_ = std::make_shared<Label>("XER PLAYER");
        waveform_ = std::make_shared<WaveformWidget>();
        spectrum_ = SpectrumAnalyzer::Create();
        spectrum_->Initialize(kSampleRate);
        spectrum_->SetFloorDb(-84.0f);
        vu_ = VuMeter::Create();
        vu_->SetCaption("OUT");
        play_btn_ = std::make_shared<Button>("Play");
        stop_btn_ = std::make_shared<Button>("Stop");
        prev_btn_ = std::make_shared<Button>("|<<");
        next_btn_ = std::make_shared<Button>(">>|");
        open_btn_ = std::make_shared<Button>("Open");
        seek_ = std::make_shared<Slider>(0.0f, 1000.0f);
        volume_knob_ = Knob::Create();
        speed_ = PlaybackSpeed::Create();
        playlist_ = std::make_shared<Playlist>();
        time_label_ = std::make_shared<Label>("0:00 / 0:00");
        playlist_title_ = std::make_shared<Label>("PLAYLIST");
        volume_caption_ = std::make_shared<Label>("VOL");
        repeat_btn_ = std::make_shared<Button>("RPT all");
        shuffle_btn_ = std::make_shared<Button>("SHF off");
        eq_low_ = Knob::Create();
        eq_mid_ = Knob::Create();
        eq_high_ = Knob::Create();
        track_label_ = std::make_shared<Label>("");

        for (const auto& w : {std::shared_ptr<Widget>(title_),
                              std::shared_ptr<Widget>(waveform_),
                              std::shared_ptr<Widget>(spectrum_),
                              std::shared_ptr<Widget>(vu_),
                              std::shared_ptr<Widget>(play_btn_),
                              std::shared_ptr<Widget>(stop_btn_),
                              std::shared_ptr<Widget>(prev_btn_),
                              std::shared_ptr<Widget>(next_btn_),
                              std::shared_ptr<Widget>(open_btn_),
                              std::shared_ptr<Widget>(seek_),
                              std::shared_ptr<Widget>(volume_knob_),
                              std::shared_ptr<Widget>(speed_),
                              std::shared_ptr<Widget>(playlist_),
                              std::shared_ptr<Widget>(time_label_),
                              std::shared_ptr<Widget>(playlist_title_),
                              std::shared_ptr<Widget>(volume_caption_),
                              std::shared_ptr<Widget>(repeat_btn_),
                              std::shared_ptr<Widget>(shuffle_btn_),
                              std::shared_ptr<Widget>(eq_low_),
                              std::shared_ptr<Widget>(eq_mid_),
                              std::shared_ptr<Widget>(eq_high_),
                              std::shared_ptr<Widget>(track_label_)}) {
            AddChild(w);
        }

        // Transport wiring.
        play_btn_->SetOnClick([this] { TogglePlay(); });
        stop_btn_->SetOnClick([this] {
            player_.Stop();
            playing_ = false;
            play_btn_->SetText("Play");
        });
        prev_btn_->SetOnClick([this] { StepTrack(-1); });
        next_btn_->SetOnClick([this] { StepTrack(1); });
        open_btn_->SetOnClick([this] { OpenFileDialog(); });
        playlist_->SetOnSelect([this](int row) { LoadTrack(row); });
        volume_knob_->SetRange(0.0f, 1.0f);
        volume_knob_->SetValue(0.8f);
        volume_knob_->SetOnValueChange([this](float v) {
            player_.SetVolume(v);
            SaveSettings(v, repeat_mode_, shuffle_);
        });
        speed_->SetOnRateChange([this](float) {
            // Rate display-only in this build: AudioPlayer has no
            // varispeed path — the pill still demonstrates the widget.
        });
        seek_->SetOnValueChanged([this](float v) {
            if (seek_->IsDragging()) {
                const double dur = player_.GetDuration();
                if (dur > 0.0) {
                    player_.Seek(dur * static_cast<double>(v) / 1000.0);
                }
            }
        });
        // Waveform press/drag seeks directly — the widget converts x to
        // time against the peaks duration it already knows.
        waveform_->SetOnSeek([this](double time_s) {
            player_.Seek(time_s);
        });
        // Repeat cycles all -> one -> off. "all" queues the following
        // track gapless, "one" re-queues the current file, "off" lets
        // playback end at the last track.
        repeat_btn_->SetOnClick([this] { CycleRepeat(); });
        shuffle_btn_->SetOnClick([this] { ToggleShuffle(); });
        // Tone knobs: -12..+12 dB, centered detent at flat.
        const auto wire_eq = [](std::shared_ptr<Widgets::Knob> knob,
                                std::atomic<float>* target) {
            knob->SetRange(-12.0f, 12.0f);
            knob->SetValue(0.0f);
            knob->SetOnValueChange(
                [target](float v) { target->store(v); });
        };
        wire_eq(eq_low_, &eq_->low_db);
        wire_eq(eq_mid_, &eq_->mid_db);
        wire_eq(eq_high_, &eq_->high_db);

        // Audio player.
        player_.Initialize(kSampleRate, 2);
        player_.SetVolume(0.8f);
        tap_ = std::make_shared<AudioTap>();
        auto tap = tap_;
        // The block processor runs ON the audio thread: the EQ chain is
        // three biquads per channel on project DSP (RBJ shelf/peak), its
        // coefficients retargeted from atomics the UI writes. Coefficient
        // swaps with continuous filter state are the standard no-click
        // tone-control approach — the state carries the signal through.
        auto eq = eq_;
        for (auto& channel_chain : eq->chains) {
            for (auto& biquad : channel_chain) {
                biquad = std::make_unique<XER::Audio::DSP::BiquadProcessor>();
            }
        }
        ConfigureEq(*eq, 0.0f, 0.0f, 0.0f);
        player_.SetBlockProcessor([tap, eq](std::vector<float>& block) {
            ApplyEq(*eq, block);
            tap->Write(block);
        });
        // Gapless advance: the engine promotes the pending buffer at the
        // sample-exact end of the current one and reports its tag on the
        // audio thread — the UI thread must never be woken from there, so
        // the tag hops through an atomic and TickUi applies it.
        player_.SetTrackAdvancedCallback([this](int64_t tag) {
            advance_tag_.store(static_cast<int>(tag),
                               std::memory_order_release);
        });
        decode_worker_ = std::thread([this] { DecodeWorkerLoop(); });

        // OS integration: tray with transport menu, media-key hotkeys,
        // taskbar progress. The window's WndProc is chained so the shell
        // messages reach the integration object.
        osi_ = std::make_unique<Platform::OsIntegration>(hwnd_);
        osi_->TrayAdd(LoadIcon(nullptr, IDI_APPLICATION), L"XER Player");
        osi_->TraySetMenu({{1, L"Play / Pause"},
                           {2, L"Next track"},
                           {3, L"Open..."},
                           {4, L"Exit"}});
        osi_->SetOnTrayCommand([this](int id) {
            // id 0 is the left-click surface activation: restore the
            // window if close-to-tray hid it.
            if (id == 0) {
                ShowWindow(hwnd_, SW_SHOW);
                ShowWindow(hwnd_, SW_RESTORE);
                SetForegroundWindow(hwnd_);
            }
            if (id == 1) TogglePlay();
            if (id == 2) StepTrack(1);
            if (id == 3) OpenFileDialog();
            if (id == 4) {
                exiting_ = true;
                DestroyWindow(hwnd_);
            }
        });
        osi_->SetOnHotkey([this](int id) {
            if (id == hk_play_) TogglePlay();
            if (id == hk_next_) StepTrack(1);
            if (id == hk_prev_) StepTrack(-1);
        });
        hk_play_ = osi_->RegisterHotkey(0, VK_MEDIA_PLAY_PAUSE);
        hk_next_ = osi_->RegisterHotkey(0, VK_MEDIA_NEXT_TRACK);
        hk_prev_ = osi_->RegisterHotkey(0, VK_MEDIA_PREV_TRACK);
        // Restore persisted session settings.
        {
            float saved_volume = 0.8f;
            int saved_repeat = 0;
            bool saved_shuffle = false;
            LoadSettings(&saved_volume, &saved_repeat, &saved_shuffle);
            volume_knob_->SetValue(saved_volume);
            player_.SetVolume(saved_volume);
            repeat_mode_ = saved_repeat;
            repeat_btn_->SetText(repeat_mode_ == kRepeatAll  ? "RPT all"
                                 : repeat_mode_ == kRepeatOne ? "RPT one"
                                                              : "RPT off");
            shuffle_ = saved_shuffle;
            shuffle_btn_->SetText(shuffle_ ? "SHF on" : "SHF off");
        }

        original_proc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            hwnd_, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(&PlayerPanel::ChainedProc)));
        // GWLP_USERDATA is owned by the XER Window itself (its WndProc
        // resolves the instance through it) — the panel pointer lives in
        // a plain static registry instead. One player window per process.
        instance_ = this;
    }

    ~PlayerPanel() override {
        {
            std::lock_guard<std::mutex> lock(decode_mutex_);
            decode_quit_ = true;
        }
        decode_cv_.notify_all();
        if (decode_worker_.joinable()) decode_worker_.join();
        if (osi_) osi_->TrayRemove();
    }

    inline static PlayerPanel* instance_ = nullptr;
    static LRESULT CALLBACK ChainedProc(HWND hwnd, UINT msg, WPARAM wparam,
                                        LPARAM lparam) {
        auto* self = instance_;
        if (self != nullptr && self->osi_ != nullptr &&
            self->osi_->HandleMessage(msg, wparam, lparam)) {
            return 0;
        }
        if (self != nullptr && self->original_proc_ != nullptr) {
            return CallWindowProcW(self->original_proc_, hwnd, msg, wparam,
                                   lparam);
        }
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    bool LoadInitial(const std::string& path) {
        if (path.empty()) return false;
        BuildPlaylist(path);
        const auto it = std::find(files_.begin(), files_.end(), path);
        const int index =
            it == files_.end() ? 0 : static_cast<int>(it - files_.begin());
        return LoadTrack(index);
    }

    // Frame pump from the window callback.
    void TickUi() {
        // A promoted gapless buffer was reported by the audio thread —
        // adopt its pre-computed metadata and queue the following track.
        const int advanced = advance_tag_.exchange(-1, std::memory_order_acquire);
        if (advanced >= 0 && advanced < static_cast<int>(files_.size())) {
            current_track_ = advanced;
            playlist_->SetSelected(advanced);
            playlist_->EnsureVisible(advanced);
            ApplyDecodedMeta(advanced);
            UpdateNowPlaying();
            pending_submitted_ = false;
            QueueNextDecode();
        }
        // Hand a decoded next track to the engine — once per track.
        if (!pending_submitted_) {
            std::lock_guard<std::mutex> lock(decode_mutex_);
            if (decoded_.ready && decoded_.index == NextTrackIndex()) {
                XER::Audio::Core::AudioSourceBuffer copy = decoded_.buffer;
                player_.SetPendingBuffer(std::move(copy), decoded_.index);
                pending_submitted_ = true;
            }
        }

        double dur = player_.GetDuration();
        double pos = player_.GetCurrentTime();
        auto state = player_.GetState();
        playing_ = state == XER::Content::Audio::PlaybackState::kPlaying;

        // Silent-clock fallback for device-less machines: WASAPI can
        // never open a stream, so Play() has no effect and the state
        // stays stopped. After a grace period the position is driven by
        // wall clock — every UI path (seek, repeat, advance) exercises
        // normally. Real playback outranks the fallback the moment the
        // engine reports playing.
        if (playing_) {
            silent_mode_ = false;
        } else if (player_.IsLoaded() && want_playing_ && !silent_mode_) {
            if (std::chrono::steady_clock::now() - play_requested_at_ >
                std::chrono::milliseconds(1500)) {
                silent_mode_ = true;
                silent_started_at_ = std::chrono::steady_clock::now();
                silent_base_pos_ = player_.GetCurrentTime();
            }
        }
        if (silent_mode_) {
            if (state == XER::Content::Audio::PlaybackState::kPaused) {
                silent_mode_ = false;
            } else {
                const double elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - silent_started_at_)
                                           .count();
                pos = silent_base_pos_ + elapsed;
                playing_ = true;
                if (dur > 0.0 && pos >= dur) {
                    // The wall-clock equivalent of the engine's track-end
                    // advance: same repeat-mode decision, same LoadTrack.
                    const int next = NextTrackIndex();
                    silent_mode_ = false;
                    if (next >= 0) {
                        LoadTrack(next);
                        pos = 0.0;
                        dur = player_.GetDuration();
                    } else {
                        want_playing_ = false;
                        pos = dur;
                    }
                }
            }
        }

        // Taskbar progress mirrors playback position.
        if (osi_ != nullptr && dur > 0.0) {
            osi_->SetTaskbarProgress(
                playing_ ? Platform::OsIntegration::ProgressState::Normal
                         : Platform::OsIntegration::ProgressState::Paused,
                static_cast<unsigned long long>(pos * 1000.0),
                static_cast<unsigned long long>(dur * 1000.0));
        }

        // Waveform progress + breathing.
        if (dur > 0.0) {
            waveform_->SetProgress(static_cast<float>(pos / dur));
            if (!seek_->IsDragging()) {
                seek_sync_ = true;
                seek_->SetValue(
                    static_cast<float>(pos / dur * 1000.0));
                seek_sync_ = false;
            }
        }
        waveform_->SetPlaying(playing_);
        play_btn_->SetText(playing_ ? "Pause" : "Play");

        // Time label.
        auto fmt = [](double s) {
            const int total = static_cast<int>(s);
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60,
                          total % 60);
            return std::string(buf);
        };
        time_label_->SetText(fmt(pos) + " / " + fmt(dur));

        // Spectrum + VU from the tap.
        uint64_t gen = 0;
        std::vector<float> block;
        const size_t n = tap_->Read(block, &gen);
        if (n > 0 && gen != last_tap_gen_) {
            last_tap_gen_ = gen;
            spectrum_->FeedSamples(block.data(), block.size());
            float peak = 0.0f;
            for (const float s : block) {
                peak = std::max(peak, std::fabs(s));
            }
            vu_->SetLevel(peak);
        } else if (!playing_) {
            vu_->SetLevel(0.0f);
        }

        spectrum_->Tick(1.0 / 30.0);
        waveform_->Tick(1.0 / 30.0);
        vu_->Tick(1.0 / 30.0);
    }

    void HandleKey(int vk) {
        if (vk == VK_SPACE) {
            TogglePlay();
        } else if (vk == VK_LEFT) {
            player_.Seek(std::max(0.0, player_.GetCurrentTime() - 5.0));
        } else if (vk == VK_RIGHT) {
            player_.Seek(player_.GetCurrentTime() + 5.0);
        } else if (vk == VK_UP) {
            volume_knob_->SetValue(
                std::min(1.0f, volume_knob_->GetValue() + 0.05f));
        } else if (vk == VK_DOWN) {
            volume_knob_->SetValue(
                std::max(0.0f, volume_knob_->GetValue() - 0.05f));
        } else if (vk == 'N') {
            StepTrack(1);
        } else if (vk == 'P') {
            StepTrack(-1);
        } else if (vk == 'O') {
            OpenFileDialog();
        } else if (vk == 'M') {
            ToggleMute();
        } else if (vk == 'S') {
            ToggleShuffle();
        } else if (vk == 'R') {
            CycleRepeat();
        }
    }

    void CycleRepeat() {
        repeat_mode_ = static_cast<RepeatMode>((repeat_mode_ + 1) % 3);
        repeat_btn_->SetText(repeat_mode_ == kRepeatAll  ? "RPT all"
                             : repeat_mode_ == kRepeatOne ? "RPT one"
                                                          : "RPT off");
        SaveSettings(volume_knob_->GetValue(), repeat_mode_, shuffle_);
        CancelDecodeQueue();
        QueueNextDecode();
    }

    void ToggleShuffle() {
        shuffle_ = !shuffle_;
        shuffle_btn_->SetText(shuffle_ ? "SHF on" : "SHF off");
        SaveSettings(volume_knob_->GetValue(), repeat_mode_, shuffle_);
        if (shuffle_) BuildShuffleOrder();
        CancelDecodeQueue();
        QueueNextDecode();
    }

    void ToggleMute() {
        if (muted_) {
            muted_ = false;
            player_.SetVolume(volume_knob_->GetValue());
        } else {
            muted_ = true;
            player_.SetVolume(0.0f);
        }
    }

    // Events are consumed by children; seek-drag state comes from
    // Slider::IsDragging instead of manual tracking here. The one
    // panel-level concern is the OS file drop: anywhere in the window
    // is a valid target, and the first audio file wins.
    bool HandleEvent(const Widgets::Event& event) override {
        if (event.type == Widgets::Event::Type::FileDrop) {
            std::istringstream stream(event.text);
            std::string line;
            std::vector<std::string> dropped;
            while (std::getline(stream, line)) {
                if (!line.empty() && IsAudioFile(fs::path(line))) {
                    dropped.push_back(line);
                }
            }
            if (dropped.empty()) return true;
            if (dropped.size() == 1) {
                LoadInitial(dropped.front());
                return true;
            }
            // Multi-file drop: the dropped set IS the playlist — the
            // folder-scan model would silently swap the user's explicit
            // selection for whatever else the directory holds.
            files_ = dropped;
            std::sort(files_.begin(), files_.end());
            std::vector<std::string> names;
            for (const auto& f : files_) {
                names.push_back(fs::path(f).filename().string());
            }
            playlist_->SetRows(std::move(names));
            if (shuffle_) BuildShuffleOrder();
            LoadTrack(0);
            return true;
        }
        return false;
    }

    void Render(Rendering::Renderer& renderer,
                const Theme::Tokens& tokens) override {
        const auto b = GetBounds();
        // Deep dark backdrop with the faintest accent glow at the top —
        // the player reads as one dark surface, not a gray window.
        renderer.FillRect(b, tokens.background, 0.0f);
        Theme::Color glow = tokens.accent;
        glow.a = 0.05f;
        renderer.FillRect({b.x, b.y, b.width, 90.0f}, glow, 0.0f);
        // Hairline under the header.
        renderer.DrawLine({b.x, b.y + 52.0f}, {b.Right(), b.y + 52.0f},
                          tokens.border, 1.0f);
        // Hairline above the transport cluster.
        const float transport_y = b.Bottom() - 118.0f;
        renderer.DrawLine({b.x, transport_y}, {b.Right(), transport_y},
                          tokens.border, 1.0f);
    }

    void Layout(const Layout::Rect& bounds) override {
        SetBounds(bounds);
        const float pad = 18.0f;
        const float x = bounds.x + pad;
        const float w = bounds.width - 2.0f * pad;

        // Header.
        title_->Layout({x, bounds.y + 12.0f, 110.0f, 28.0f});
        track_label_->Layout(
            {x + 110.0f, bounds.y + 16.0f, w - 110.0f - 320.0f, 22.0f});
        open_btn_->Layout(
            {bounds.Right() - pad - 86.0f, bounds.y + 12.0f, 86.0f, 30.0f});
        speed_->Layout({bounds.Right() - pad - 86.0f - 70.0f,
                        bounds.y + 14.0f, 62.0f, 28.0f});

        // Left column: playlist.
        const float col_w = 232.0f;
        const float content_top = bounds.y + 62.0f;
        const float content_bottom = bounds.Bottom() - 128.0f;
        playlist_title_->Layout({x, content_top, col_w, 18.0f});
        playlist_->Layout({x, content_top + 22.0f, col_w,
                           content_bottom - content_top - 22.0f});

        // Center column: waveform over spectrum at full width. The VU
        // is an analog needle gauge — it belongs in a square-ish region,
        // not a vertical strip, so it lives in the transport row where
        // the height budget matches its aspect.
        const float cx = x + col_w + pad;
        const float cw = bounds.Right() - pad - cx;
        const float wave_h =
            (content_bottom - content_top) * 0.55f;
        waveform_->Layout({cx, content_top, cw, wave_h});
        spectrum_->Layout({cx, content_top + wave_h + 10.0f, cw,
                           content_bottom - content_top - wave_h - 10.0f});

        // Transport row.
        const float ty = bounds.Bottom() - 118.0f + 12.0f;
        prev_btn_->Layout({x, ty, 52.0f, 34.0f});
        play_btn_->Layout({x + 60.0f, ty, 92.0f, 34.0f});
        stop_btn_->Layout({x + 160.0f, ty, 72.0f, 34.0f});
        next_btn_->Layout({x + 240.0f, ty, 52.0f, 34.0f});
        time_label_->Layout({x + 306.0f, ty + 4.0f, 140.0f, 24.0f});
        repeat_btn_->Layout({x + 440.0f, ty, 74.0f, 30.0f});
        shuffle_btn_->Layout({x + 522.0f, ty, 74.0f, 30.0f});

        // Volume cluster right-aligned, VU needle meter just left of it
        // — the transport row's 118px band fits a proper square gauge.
        volume_knob_->Layout(
            {bounds.Right() - pad - 64.0f, ty - 8.0f, 52.0f, 52.0f});
        volume_caption_->Layout(
            {bounds.Right() - pad - 60.0f, ty + 44.0f, 48.0f, 16.0f});
        vu_->Layout({bounds.Right() - pad - 64.0f - 118.0f, ty - 14.0f,
                     108.0f, 100.0f});
        // Tone trio just left of the VU — small knobs, vertical center
        // of the transport row.
        const float eq_x = bounds.Right() - pad - 64.0f - 118.0f - 172.0f;
        eq_low_->Layout({eq_x, ty - 4.0f, 40.0f, 40.0f});
        eq_mid_->Layout({eq_x + 44.0f, ty - 4.0f, 40.0f, 40.0f});
        eq_high_->Layout({eq_x + 88.0f, ty - 4.0f, 40.0f, 40.0f});

        // Seek bar along the very bottom.
        seek_->Layout({x, bounds.Bottom() - 34.0f, w, 22.0f});
    }
    using Widgets::Widget::Layout;

    Layout::Size GetMinSize() const override { return {720.0f, 520.0f}; }
    Layout::Size GetPreferredSize() const override {
        return {960.0f, 640.0f};
    }
    Layout::Size GetMaxSize() const override {
        return {100000.0f, 100000.0f};
    }

private:
    static bool IsAudioFile(const fs::path& p) {
        static const char* kExts[] = {".mp3", ".wav", ".flac", ".ogg",
                                      ".m4a", ".aac", ".opus", ".wma"};
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        for (const char* e : kExts) {
            if (ext == e) return true;
        }
        return false;
    }

    void BuildPlaylist(const std::string& around_file) {
        files_.clear();
        std::vector<std::string> names;
        const fs::path dir = fs::path(around_file).parent_path();
        std::error_code ec;
        if (!dir.empty() && fs::exists(dir, ec)) {
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                if (entry.is_regular_file() && IsAudioFile(entry.path())) {
                    files_.push_back(entry.path().string());
                }
            }
            std::sort(files_.begin(), files_.end());
        }
        if (files_.empty()) files_.push_back(around_file);
        for (const auto& f : files_) {
            names.push_back(fs::path(f).filename().string());
        }
        playlist_->SetRows(std::move(names));
    }

    bool LoadTrack(int index) {
        if (index < 0 || index >= static_cast<int>(files_.size())) {
            return false;
        }
        const std::string& path = files_[index];
        current_track_ = index;
        playlist_->SetSelected(index);

        // Decode once through the project loader: the buffer feeds both
        // the player and the waveform peaks.
        XER::Audio::Core::AudioSourceLoadOptions opts;
        opts.input_path = path;
        opts.raw_sample_rate = kSampleRate;
        opts.target_sample_rate = kSampleRate;
        opts.target_channels = 2;
        XER::Audio::Core::AudioSourceBuffer buffer;
        std::string error;
        if (!XER::Audio::Core::AudioSourceLoader::Load(opts, &buffer,
                                                       &error)) {
            return false;
        }
        ComputePeaks(buffer);

        XER::Audio::Core::AudioSourceBuffer player_buffer = buffer;
        if (!player_.LoadFromBuffer(std::move(player_buffer))) {
            return false;
        }
        player_.Play();
        playing_ = true;
        want_playing_ = true;
        play_requested_at_ = std::chrono::steady_clock::now();
        silent_mode_ = false;
        // A manual load invalidates whatever was queued behind the old
        // track — LoadFromBuffer clears the pending queue internally;
        // flush our decode side and re-queue for the new position.
        CancelDecodeQueue();
        pending_submitted_ = false;
        QueueNextDecode();
        playlist_->EnsureVisible(index);
        UpdateNowPlaying();
        Invalidate();
        return true;
    }

    void UpdateNowPlaying() {
        if (current_track_ < 0 ||
            current_track_ >= static_cast<int>(files_.size())) {
            return;
        }
        const std::string name =
            fs::path(files_[current_track_]).filename().string();
        track_label_->SetText(name);
        const std::wstring wide(name.begin(), name.end());
        SetWindowTextW(hwnd_, (L"XER Player — " + wide).c_str());
    }

    // Which track should play after the current one, honoring the
    // repeat mode and shuffle order. -1: nothing queued.
    int NextTrackIndex() const {
        if (files_.empty() || current_track_ < 0) return -1;
        const int count = static_cast<int>(files_.size());
        if (repeat_mode_ == kRepeatOne) return current_track_;
        if (!shuffle_) {
            if (repeat_mode_ == kRepeatOff && current_track_ >= count - 1) {
                return -1;
            }
            return (current_track_ + 1) % count;
        }
        // Shuffle walks the permutation; in repeat-off it ends after the
        // last permutation entry, in repeat-all it wraps the cycle.
        const auto it = std::find(shuffle_order_.begin(),
                                  shuffle_order_.end(), current_track_);
        if (it == shuffle_order_.end()) return (current_track_ + 1) % count;
        const size_t pos = static_cast<size_t>(it - shuffle_order_.begin());
        if (pos + 1 < shuffle_order_.size()) return shuffle_order_[pos + 1];
        return repeat_mode_ == kRepeatOff ? -1 : shuffle_order_[0];
    }

    void BuildShuffleOrder() {
        shuffle_order_.resize(files_.size());
        for (size_t i = 0; i < files_.size(); ++i) {
            shuffle_order_[i] = static_cast<int>(i);
        }
        // Fisher-Yates on a time seed — good enough for playback order.
        unsigned seed = static_cast<unsigned>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        for (size_t i = shuffle_order_.size(); i > 1; --i) {
            seed = seed * 1664525u + 1013904223u;
            const size_t j = seed % i;
            std::swap(shuffle_order_[i - 1], shuffle_order_[j]);
        }
        // The current track must lead its cycle, or the "next" hop would
        // teleport away mid-play.
        const auto it = std::find(shuffle_order_.begin(),
                                  shuffle_order_.end(), current_track_);
        if (it != shuffle_order_.end()) {
            std::iter_swap(it, shuffle_order_.begin());
        }
    }

    void QueueNextDecode() {
        const int next = NextTrackIndex();
        if (next < 0) return;
        std::lock_guard<std::mutex> lock(decode_mutex_);
        decode_queue_.push_back({files_[next], next});
        decode_cv_.notify_one();
    }

    void CancelDecodeQueue() {
        std::lock_guard<std::mutex> lock(decode_mutex_);
        decode_queue_.clear();
        decoded_.ready = false;
    }

    // Worker thread: decodes the next track outside both the UI and
    // audio threads, so a 100ms file decode never stalls either. Peaks
    // are computed here too — the advance path then touches nothing
    // but already-prepared data.
    void DecodeWorkerLoop() {
        for (;;) {
            DecodeRequest request;
            {
                std::unique_lock<std::mutex> lock(decode_mutex_);
                decode_cv_.wait(lock, [this] {
                    return decode_quit_ || !decode_queue_.empty();
                });
                if (decode_quit_) return;
                request = decode_queue_.front();
                decode_queue_.pop_front();
                // Stale entries (a newer manual load reset the queue)
                // never reach here — the clear happens under the lock.
            }
            XER::Audio::Core::AudioSourceLoadOptions opts;
            opts.input_path = request.path;
            opts.raw_sample_rate = kSampleRate;
            opts.target_sample_rate = kSampleRate;
            opts.target_channels = 2;
            XER::Audio::Core::AudioSourceBuffer buffer;
            std::string error;
            if (!XER::Audio::Core::AudioSourceLoader::Load(opts, &buffer,
                                                           &error)) {
                continue;
            }
            std::vector<std::pair<float, float>> peaks =
                ComputePeaksData(buffer);
            std::lock_guard<std::mutex> lock(decode_mutex_);
            decoded_.index = request.index;
            decoded_.peaks = std::move(peaks);
            decoded_.duration = buffer.frame_count > 0
                ? static_cast<float>(buffer.frame_count) /
                      static_cast<float>(buffer.sample_rate)
                : 0.0f;
            decoded_.buffer = buffer;
            decoded_.ready = true;
        }
    }

    // After a gapless advance the waveform/title must reflect the NEW
    // track — the worker prepared both before the engine switched.
    void ApplyDecodedMeta(int index) {
        std::lock_guard<std::mutex> lock(decode_mutex_);
        if (decoded_.ready && decoded_.index == index) {
            waveform_->SetPeaks(decoded_.peaks, decoded_.duration);
        }
    }

    static std::vector<std::pair<float, float>> ComputePeaksData(
        const XER::Audio::Core::AudioSourceBuffer& buffer) {
        constexpr size_t kColumns = 480;
        std::vector<std::pair<float, float>> peaks(kColumns, {0.0f, 0.0f});
        if (buffer.frame_count == 0 || buffer.samples.empty()) {
            return peaks;
        }
        const size_t frames = buffer.frame_count;
        const int channels = std::max(1, buffer.channels);
        const size_t per_col = std::max<size_t>(1, frames / kColumns);
        for (size_t col = 0; col < kColumns; ++col) {
            const size_t begin = col * per_col;
            const size_t end = std::min(begin + per_col, frames);
            float lo = 0.0f, hi = 0.0f;
            for (size_t f = begin; f < end; ++f) {
                float s = 0.0f;
                for (int c = 0; c < channels; ++c) {
                    s = std::max(s, std::fabs(
                                        buffer.samples[f * channels + c]));
                }
                hi = std::max(hi, s);
                lo = std::min(lo, -s);
            }
            peaks[col] = {lo, hi};
        }
        return peaks;
    }

    void ComputePeaks(const XER::Audio::Core::AudioSourceBuffer& buffer) {
        // Min/max pairs per display column — the audiowaveform model.
        auto peaks = ComputePeaksData(buffer);
        const double duration = buffer.frame_count > 0
            ? static_cast<double>(buffer.frame_count) / buffer.sample_rate
            : 0.0;
        waveform_->SetPeaks(std::move(peaks),
                            static_cast<float>(duration));
    }

    void StepTrack(int delta) {
        if (files_.empty()) return;
        const int count = static_cast<int>(files_.size());
        const int next =
            ((current_track_ + delta) % count + count) % count;
        LoadTrack(next);
    }

    void TogglePlay() {
        if (!player_.IsLoaded()) {
            if (!files_.empty()) LoadTrack(std::max(0, current_track_));
            return;
        }
        if (playing_) {
            player_.Pause();
            want_playing_ = false;
            silent_mode_ = false;
        } else {
            player_.Play();
            want_playing_ = true;
            play_requested_at_ = std::chrono::steady_clock::now();
            silent_mode_ = false;
        }
    }

    void OpenFileDialog() {
        char file[MAX_PATH] = {};
        OPENFILENAMEA ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrFilter =
            "Audio files\0*.mp3;*.wav;*.flac;*.ogg;*.m4a;*.aac;*.opus;"
            "*.wma\0All files\0*.*\0";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameA(&ofn)) {
            const std::string path = file;
            BuildPlaylist(path);
            const auto it = std::find(files_.begin(), files_.end(), path);
            LoadTrack(it == files_.end()
                          ? 0
                          : static_cast<int>(it - files_.begin()));
        }
    }

    HWND hwnd_ = nullptr;
    XER::Content::Audio::AudioPlayer player_;
    std::shared_ptr<AudioTap> tap_;
    uint64_t last_tap_gen_ = 0;

    std::shared_ptr<Widgets::Label> title_;
    std::shared_ptr<Widgets::WaveformWidget> waveform_;
    std::shared_ptr<Widgets::SpectrumAnalyzer> spectrum_;
    std::shared_ptr<Widgets::VuMeter> vu_;
    std::shared_ptr<Widgets::Button> play_btn_;
    std::shared_ptr<Widgets::Button> stop_btn_;
    std::shared_ptr<Widgets::Button> prev_btn_;
    std::shared_ptr<Widgets::Button> next_btn_;
    std::shared_ptr<Widgets::Button> open_btn_;
    std::shared_ptr<Widgets::Slider> seek_;
    std::shared_ptr<Widgets::Knob> volume_knob_;
    std::shared_ptr<Widgets::PlaybackSpeed> speed_;
    std::shared_ptr<Playlist> playlist_;
    std::shared_ptr<Widgets::Label> time_label_;
    std::shared_ptr<Widgets::Label> playlist_title_;
    std::shared_ptr<Widgets::Label> volume_caption_;

    std::vector<std::string> files_;
    int current_track_ = -1;
    bool playing_ = false;
    bool seek_sync_ = false;

    // Repeat + gapless machinery.
    enum RepeatMode { kRepeatAll = 0, kRepeatOne = 1, kRepeatOff = 2 };
    int repeat_mode_ = kRepeatAll;
    struct DecodeRequest {
        std::string path;
        int index;
    };
    struct DecodedTrack {
        int index = -1;
        bool ready = false;
        float duration = 0.0f;
        std::vector<std::pair<float, float>> peaks;
        XER::Audio::Core::AudioSourceBuffer buffer;
    };
    std::thread decode_worker_;
    std::mutex decode_mutex_;
    std::condition_variable decode_cv_;
    std::deque<DecodeRequest> decode_queue_;
    DecodedTrack decoded_;
    bool decode_quit_ = false;
    std::atomic<int> advance_tag_{-1};
    bool pending_submitted_ = false;

    // Silent-clock fallback state.
    bool silent_mode_ = false;
    bool want_playing_ = false;
    std::chrono::steady_clock::time_point play_requested_at_{};
    std::chrono::steady_clock::time_point silent_started_at_{};
    double silent_base_pos_ = 0.0;

    // OS integration.
    std::unique_ptr<Platform::OsIntegration> osi_;
    WNDPROC original_proc_ = nullptr;
    int hk_play_ = 0;
    int hk_next_ = 0;
    int hk_prev_ = 0;
    bool exiting_ = false;

    std::shared_ptr<EqState> eq_;
    std::shared_ptr<Widgets::Knob> eq_low_;
    std::shared_ptr<Widgets::Knob> eq_mid_;
    std::shared_ptr<Widgets::Knob> eq_high_;
    std::shared_ptr<Widgets::Button> repeat_btn_;
    std::shared_ptr<Widgets::Button> shuffle_btn_;
    std::shared_ptr<Widgets::Label> track_label_;
    bool shuffle_ = false;
    std::vector<int> shuffle_order_;
    bool muted_ = false;
};

// Defined AFTER WinMain below — see the note at the bottom.
int main();

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    // Command-line file argument, if any.
    std::string initial_file;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {
        const std::wstring wide = argv[1];
        initial_file.assign(wide.begin(), wide.end());
    }
    if (argv) LocalFree(argv);

    auto& app = XER::UI::Core::Application::Instance();
    app.SetAppName("XER Audio Player");
    if (!app.Initialize()) return 1;

    auto window = std::make_shared<XER::UI::Core::Window>();
    if (!window->Create("XER Audio Player", 960, 640)) return 1;
    window->SetTheme(XER::UI::Theme::Variant::Dark);

    auto panel =
        std::make_shared<PlayerPanel>(window->GetHWND());
    window->SetContent(panel);
    // Close hides to the tray instead of exiting — the tray menu owns
    // the real exit. This is the canonical lifecycle for audio players.
    window->SetCloseHides(true);

    if (!initial_file.empty()) {
        panel->LoadInitial(initial_file);
    }

    window->SetFrameCallback([panel] { panel->TickUi(); }, 33);
    window->Show();
    (void)instance;
    return app.Run();
}

// The xersync prefix libraries (libXER-icu, libsqlite3) ship objects that
// carry their own main(); the MinGW CRT prefers main over WinMain when
// both link, and --allow-multiple-definition then silently hands the
// process entry to a library's CLI. This object is first on the link
// line, so defining the console entry here guarantees the CRT resolves
// main to the player regardless of what the libraries drag in.
int main() {
    return WinMain(GetModuleHandleW(nullptr), nullptr, nullptr, SW_SHOW);
}
