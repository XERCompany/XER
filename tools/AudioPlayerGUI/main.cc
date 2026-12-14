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
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include "audio_core/audio_source_loader.h"
#include "content/audio/audio_player.h"
#include "core/application.h"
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

    void Render(Rendering::Renderer& renderer,
                const Theme::Tokens& tokens) override {
        const auto b = GetBounds();
        renderer.FillRect(b, tokens.input, tokens.radius_medium);
        renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);
        renderer.PushClip(b);
        const float row_h = 30.0f;
        for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
            const float ry = b.y + 6.0f + static_cast<float>(i) * row_h;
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
        if (event.type == XER::UI::Widgets::Event::Type::MouseMove) {
            const int row =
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
            const int row =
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
    std::function<void(int)> on_select_;
};

} // namespace

// ---------------------------------------------------------------------------
// Root panel: owns the layout, the player and the widget wiring.
class PlayerPanel final : public Widgets::Widget {
public:
    explicit PlayerPanel(HWND hwnd) : hwnd_(hwnd) {
        using namespace Widgets;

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
                              std::shared_ptr<Widget>(volume_caption_)}) {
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

        // Audio player.
        player_.Initialize(kSampleRate, 2);
        player_.SetVolume(0.8f);
        tap_ = std::make_shared<AudioTap>();
        auto tap = tap_;
        player_.SetBlockProcessor([tap](std::vector<float>& block) {
            tap->Write(block);
        });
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
        const double dur = player_.GetDuration();
        const double pos = player_.GetCurrentTime();
        const auto state = player_.GetState();
        playing_ = state == XER::Content::Audio::PlaybackState::kPlaying;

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
            while (std::getline(stream, line)) {
                const std::string lower = [&] {
                    std::string l = line;
                    for (auto& c : l) c = static_cast<char>(tolower(c));
                    return l;
                }();
                for (const char* ext : {".mp3", ".wav", ".flac", ".ogg",
                                        ".m4a", ".aac", ".opus", ".wma"}) {
                    if (lower.size() > 4 &&
                        lower.compare(lower.size() - strlen(ext),
                                      strlen(ext), ext) == 0) {
                        LoadInitial(line);
                        return true;
                    }
                }
            }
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
        title_->Layout({x, bounds.y + 12.0f, 220.0f, 28.0f});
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

        // Center column: waveform over spectrum, VU strip on the right.
        const float cx = x + col_w + pad;
        const float cw = bounds.Right() - pad - cx;
        const float vu_w = 30.0f;
        const float wave_h =
            (content_bottom - content_top) * 0.55f;
        waveform_->Layout(
            {cx, content_top, cw - vu_w - 10.0f, wave_h});
        spectrum_->Layout({cx, content_top + wave_h + 10.0f,
                           cw - vu_w - 10.0f,
                           content_bottom - content_top - wave_h - 10.0f});
        vu_->Layout({cx + cw - vu_w, content_top, vu_w,
                     content_bottom - content_top});

        // Transport row.
        const float ty = bounds.Bottom() - 118.0f + 12.0f;
        prev_btn_->Layout({x, ty, 52.0f, 34.0f});
        play_btn_->Layout({x + 60.0f, ty, 92.0f, 34.0f});
        stop_btn_->Layout({x + 160.0f, ty, 72.0f, 34.0f});
        next_btn_->Layout({x + 240.0f, ty, 52.0f, 34.0f});
        time_label_->Layout({x + 306.0f, ty + 4.0f, 140.0f, 24.0f});

        // Volume cluster right-aligned.
        volume_knob_->Layout(
            {bounds.Right() - pad - 64.0f, ty - 8.0f, 52.0f, 52.0f});
        volume_caption_->Layout(
            {bounds.Right() - pad - 60.0f, ty + 44.0f, 48.0f, 16.0f});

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
        Invalidate();
        return true;
    }

    void ComputePeaks(const XER::Audio::Core::AudioSourceBuffer& buffer) {
        // Min/max pairs per display column — the audiowaveform model.
        constexpr size_t kColumns = 480;
        std::vector<std::pair<float, float>> peaks(kColumns, {0.0f, 0.0f});
        if (buffer.frame_count == 0 || buffer.samples.empty()) {
            waveform_->SetPeaks(std::move(peaks), 1.0f);
            return;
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
        const double duration = static_cast<double>(frames) /
                                buffer.sample_rate;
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
        } else {
            player_.Play();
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
