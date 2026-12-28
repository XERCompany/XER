// Implementation of smoke_checks.h — see the header for the contract.
// Each check returns an empty string on success or a one-line failure
// reason. Keep every check synchronous and cheap: the whole suite is
// expected to finish in a few seconds; the watchdog in RunAll() is
// the hard cap, not the budget.
#include "smoke_checks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <json/json.h>

#include "ai/ai_bounce.h"
#include "ai/face_detect.h"
#include "ai/img2img_runner.h"
#include "ai/object_track.h"
#include "ai/rife_interp.h"
#include "ai/sam2_track.h"
#include "ai/silence_detect.h"
#include "ai/silero_vad.h"
#include "ai/smart_reframe.h"
#include "ai/upscale_x4v3.h"
#include "ai/whisper_transcribe.h"
#include "ai_tags.h"
#include "app_runtime/app_runtime.h"
#include "app_runtime/js_engine.h"  // complete type for BootResult dtor
#include "audio_edit/audio_document.h"
#include "audio_edit/audio_io.h"
#include "audio_mixer.h"
#include "audio_sync.h"
#include "builtin_fx.h"
#include "captions.h"
#include "cef/cef_ext_scheme.h"
#include "compositor.h"
#include "content/ai/find_object/find_object.h"  // YA.AIFindObject
#include "content/ai/onnx_session/onnx_session.h"
#include "lab/ai_ops.h"
#include "lab/object_ops.h"
#include "content/video/video_info.h"
#include "effect_frame_cache.h"
#include "export_engine.h"
#include "export_preset.h"
#include "extensions/ext_host.h"
#include "font_catalog.h"
#include "voice_isolate.h"
#include "frame.h"
#include "frame_exporter.h"
#include "frame_render/frame_render.h"   // YA.FrameRender
#include "generated_source.h"
#include "gpu_video/cuda_decode.h"       // YA.CUDADecode
#include "gpu_video/cuda_encode.h"       // YA.CUDAEncode
#include "helper/path_utils.h"
#include "helper/string_utils.h"
#include "js_fx.h"
#include "keyboard_map.h"
#include "l2_frame_cache.h"
#include "lut_manager.h"
#include "media_catalog.h"
#include "media_decoder.h"               // MakeGpuDecoder / IMediaDecoder
#include "media_worker_client.h"
#include "media_worker_protocol.h"
#include "nn_probe.h"
#include "photo/adjust_ops.h"
#include "photo/brush.h"
#include "photo/document.h"
#include "photo/layer_ops.h"
#include "photo/mask_ops.h"
#include "photo/photo_history.h"
#include "photo/retouch.h"
#include "photo/selection.h"
#include "photo/tile_store.h"
#include "photo/xerphoto.h"
#include "playback/auto_cacher.h"
#include "playback/preview_engine.h"
#include "plugin_host.h"
#include "poster_cache.h"
#include "project_autosave.h"
#include "project_store.h"
#include "proxy_manager.h"
#include "records_store.h"
#include "rendering/renderer.h"          // Renderer seam for FrameRender check
#include "rendering/render_store.h"      // store-transport smoke path
#include "sequence_preset.h"
#include "source_edit.h"
#include "timecode.h"
#include "timeline_history.h"
#include "timeline_model.h"
#include "transcript_edit.h"
#include "transitions_lib.h"
#include "tz/tz.h"
#include "url_import.h"
#include "worker_pipe.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "xer_transition_bridge.h"

#if defined(_WIN32)
#include <windows.h>   // GetModuleFileNameW — worker-exe sibling lookup
// windows.h redefines DrawText -> DrawTextW; rendering/renderer.h was
// included above (before this) so its self-undef already ran and is
// not re-applied under the include guard — drop the macro again for
// the Renderer overrides below.
#ifdef DrawText
    #undef DrawText
#endif
#endif

namespace XER::VideoEditor {
namespace {

// Canonical importable-media extension list — the single source of
// truth behind MediaImportExtensions(); see smoke_checks.h for why it
// lives in the UI-free core.
const std::string kMediaImportExtensions =
    // video containers FFmpeg demuxes
    "mp4;m4v;mkv;mov;qt;avi;divx;wmv;asf;webm;mpg;mpeg;mpe;m1v;m2v;mpv;"
    "ts;mts;m2ts;vob;3gp;3g2;flv;f4v;mxf;dv;dif;ogv;rm;rmvb;y4m;nut;bik;amv;"
    // audio-only containers
    "wav;mp3;m4a;m4b;aac;flac;ogg;oga;opus;wma;aif;aiff;aifc;mka;ac3;"
    "eac3;dts;amr;au;caf;wv;ape;tta;spx;voc;gsm;oma;"
    // still images (FFmpeg image2 + the still_image.cc set)
    "png;jpg;jpeg;jpe;bmp;dib;gif;tif;tiff;webp;tga;ppm;pgm;pbm;pam;xpm;"
    "avif;heic;exr;dpx;hdr;psd;pfm;raw;cr2;nef;arw;dng;ora";

}  // namespace

const std::string& MediaImportExtensions() {
    return kMediaImportExtensions;
}

bool IsMediaImportPath(const std::string& utf8_path) {
    // Extension after the last '.', unless a path separator follows
    // it (a dot inside a directory name is not an extension).
    const std::size_t dot = utf8_path.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= utf8_path.size()) {
        return false;
    }
    const std::size_t sep = utf8_path.find_last_of("/\\");
    if (sep != std::string::npos && sep > dot) return false;
    const std::string ext =
        XER::Helper::String::ToLowerAscii(utf8_path.substr(dot + 1));
    // Token-compare, never substring — "xmp4" must not match "mp4".
    std::size_t pos = 0;
    while (true) {
        const std::size_t next = kMediaImportExtensions.find(';', pos);
        const std::string_view token =
            std::string_view(kMediaImportExtensions)
                .substr(pos, next == std::string::npos
                                 ? std::string::npos
                                 : next - pos);
        if (token == ext) return true;
        if (next == std::string::npos) return false;
        pos = next + 1;
    }
}

namespace Smoke {
namespace {

namespace Path = XER::Helper::Path;
namespace FFmpeg = XER::Bridge::FFmpeg;

// Hard cap for the entire run — a hung check must not block callers.
// This is a hang bound, not a timing budget: worker-process spawns,
// delay-loaded backend DLL closures (ggml_backend_load_all, the
// ~50-DLL OpenCV set), and the FFmpeg export legitimately take tens
// of seconds on a cold disk / indexer-scanned machine.
constexpr int kWatchdogSeconds = 480;

// Scratch area for the file-backed checks (store, autosave, catalog,
// presets, export). Distinct from the unit-test dir so a smoke run
// never collides with XER_VideoEditor_Tests fixtures.
std::filesystem::path SmokeTempDir() {
    const auto dir = std::filesystem::temp_directory_path() /
                     "xer_video_editor_smoke";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::string Utf8Path(const std::filesystem::path& p) {
    return Path::ToUtf8(p);
}

// Checked-in pixel baselines live in the SOURCE tree at
// tools/video_editor/tests/baselines — the exe sits under
// out/build/<preset>/bin/, so the dir is located by walking ancestors
// of the exe path (and the CWD as a fallback) until a directory that
// contains tools/video_editor/CMakeLists.txt turns up; that anchor
// keeps a stray same-named folder from fooling the search.
// XER_VE_BASELINE_DIR overrides discovery entirely. Empty = not found.
std::filesystem::path SmokeBaselineDir() {
    if (const char* env = std::getenv("XER_VE_BASELINE_DIR");
        env != nullptr && *env != '\0') {
        return Path::FromUtf8(env);
    }
    std::error_code ec;
    std::vector<std::filesystem::path> starts;
#if defined(_WIN32)
    wchar_t exe[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH) != 0) {
        starts.push_back(std::filesystem::path(exe).parent_path());
    }
#elif defined(__linux__)
    const auto self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) starts.push_back(self.parent_path());
#endif
    starts.push_back(std::filesystem::current_path(ec));
    for (const auto& start : starts) {
        std::filesystem::path dir = start;
        for (int up = 0; up < 8; ++up) {
            const auto ve = dir / "tools" / "video_editor";
            if (std::filesystem::exists(ve / "CMakeLists.txt", ec)) {
                return ve / "tests" / "baselines";
            }
            const auto parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
    }
    return {};
}

// PNG -> packed RGB8 via the FFmpeg image2 decode path — the same
// bridge FrameExporter wrote the file through, so encode/decode stay
// version-paired. Handles the packed layouts the PNG decoder emits
// (rgba/bgra/argb/abgr/rgb24/bgr24/gray); anything else (planar gbrp,
// 16-bit, palette) fails loudly so the diff never silently compares
// the wrong channels.
bool DecodePngToRgb8(const std::string& path,
                     std::vector<std::uint8_t>* rgb, int* width,
                     int* height, std::string* err) {
    std::vector<FFmpeg::VideoFrameInfo> frames;
    if (!FFmpeg::DecodeVideoFrames(path, 0, 1, &frames, err) ||
        frames.empty()) {
        if (err != nullptr && err->empty()) *err = "no frame decoded";
        return false;
    }
    const FFmpeg::VideoFrameInfo& f = frames.front();
    const std::string& fmt = f.pixel_format;
    int ch = 0, r = 0, g = 0, b = 0;   // channels + byte offsets
    if (fmt == "rgba")       { ch = 4; r = 0; g = 1; b = 2; }
    else if (fmt == "bgra")  { ch = 4; r = 2; g = 1; b = 0; }
    else if (fmt == "argb")  { ch = 4; r = 1; g = 2; b = 3; }
    else if (fmt == "abgr")  { ch = 4; r = 3; g = 2; b = 1; }
    else if (fmt == "rgb24" || fmt == "rgb")
        { ch = 3; r = 0; g = 1; b = 2; }
    else if (fmt == "bgr24" || fmt == "bgr")
        { ch = 3; r = 2; g = 1; b = 0; }
    else if (fmt == "gray" || fmt == "gray8") {
        ch = 1;   // r/g/b all read offset 0
    } else {
        if (err != nullptr) {
            *err = "unsupported decoded pixel format '" + fmt + "'";
        }
        return false;
    }
    const std::size_t pixels =
        static_cast<std::size_t>(f.width) * f.height;
    if (f.width <= 0 || f.height <= 0 ||
        f.data.size() < pixels * static_cast<std::size_t>(ch)) {
        if (err != nullptr) *err = "decoded buffer short for " + fmt;
        return false;
    }
    rgb->resize(pixels * 3);
    const std::uint8_t* src = f.data.data();
    for (std::size_t i = 0; i < pixels; ++i) {
        (*rgb)[3 * i + 0] = src[ch * i + r];
        (*rgb)[3 * i + 1] = src[ch * i + g];
        (*rgb)[3 * i + 2] = src[ch * i + b];
    }
    *width = f.width;
    *height = f.height;
    return true;
}

Clip MakeGeneratedClip(const std::string& id, int track, double start,
                       double duration, SourceKind kind,
                       const std::string& param) {
    Clip clip;
    clip.id = id;
    clip.track = track;
    clip.timeline_start = start;
    clip.duration = duration;
    clip.source.kind = kind;  // source_path stays empty — no media file
    clip.source.param = param;
    return clip;
}

// Small all-procedural project shared by the render-path checks:
// one generated bars clip on V1 plus an empty A1 — no decoder is ever
// opened, so these checks are truly headless.
Project MakeRenderProject(int width, int height, int fps_num) {
    Project project;
    project.width = width;
    project.height = height;
    project.fps_num = fps_num;
    project.fps_den = 1;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    project.tracks.push_back(Track{TrackKind::Audio, "A1"});
    project.clips.push_back(MakeGeneratedClip(
        "bars", 0, 0.0, 1.0, SourceKind::ColorBars, "smpte75"));
    return project;
}

// ---- checks ---------------------------------------------------------

// Assets-layer boot: app.yaml + V8 runtime.js + window.yaml. This is
// the same path RunGui takes before creating the window — it catches
// a broken/missing assets deploy, a dead JS engine, and malformed
// yaml without needing a visible window.
std::string CheckAppBoot() {
    std::string status;
    auto boot = AppRuntime::Boot(&status);
    if (!boot.ok) {
        return boot.error.empty() ? "assets boot failed"
                                  : "assets boot failed: " + boot.error;
    }
    if (boot.window.width <= 0 || boot.window.height <= 0) {
        return "window config has non-positive size";
    }
    // The BootResult owns the engine; clear the published pointer
    // before it dies so nothing dereferences a stale JsEngine.
    AppRuntime::SharedBootEngine() = nullptr;
    return {};
}

std::string CheckTimecode() {
    for (const double seconds : {0.0, 1.5, 61.04, 3661.5}) {
        const std::string text = FormatTimecode(seconds, 30, 1);
        if (text.size() != 11 || text[2] != ':' || text[5] != ':' ||
            text[8] != ':') {
            return "FormatTimecode produced '" + text + "'";
        }
        double parsed = -1.0;
        if (!ParseTimecode(text, 30, 1, &parsed)) {
            return "ParseTimecode rejected '" + text + "'";
        }
        const std::int64_t want = SecondsToFrames(seconds, 30, 1);
        const std::int64_t got = ParseToFrames(text, 30, 1);
        if (got != want) {
            return "round trip mismatch for '" + text + "'";
        }
    }
    if (ParseTimecode("not-a-timecode", 30, 1, nullptr) ||
        ParseTimecode("00:00:61:00", 30, 1, nullptr)) {
        return "accepted a malformed timecode";
    }
    return {};
}

std::string CheckSequencePresets() {
    const auto presets = BuiltinSequencePresets();
    if (presets.size() < 3) {
        return "too few builtin sequence presets";
    }
    for (const auto& preset : presets) {
        Project project;
        if (!ApplySequencePreset(preset, &project)) {
            return "ApplySequencePreset rejected '" + preset.name + "'";
        }
        if (project.width != preset.w || project.height != preset.h ||
            project.fps_num != preset.fps_num ||
            project.fps_den != preset.fps_den) {
            return "ApplySequencePreset misapplied '" + preset.name + "'";
        }
    }
    const SequencePreset found =
        FindPreset(presets.front().w, presets.front().h,
                   presets.front().fps_num, presets.front().fps_den);
    if (found.name.empty()) {
        return "FindPreset missed a builtin geometry";
    }
    return {};
}

std::string CheckTimelineModel() {
    Project project;
    project.width = 320;
    project.height = 180;
    project.fps_num = 30;
    project.fps_den = 1;
    std::string err;

    if (AddTrack(project, TrackKind::Video, "V1") != 0 ||
        AddTrack(project, TrackKind::Audio, "A1") != 1) {
        return "AddTrack returned unexpected indices";
    }

    const MediaBounds media{60.0, true};
    Clip clip;
    clip.id = "smoke-c1";
    clip.source_path = "clip.mp4";
    clip.track = 0;
    clip.duration = 5.0;
    if (!AddClip(project, clip, media, &err)) {
        return "AddClip rejected a valid clip: " + err;
    }

    // Invariant checks: overlap and audio-on-video must be rejected
    // transactionally (the project keeps its one clip).
    Clip overlap = clip;
    overlap.id = "smoke-c2";
    overlap.timeline_start = 2.0;
    if (AddClip(project, overlap, media, nullptr)) {
        return "AddClip accepted an overlapping clip";
    }
    if (project.clips.size() != 1) {
        return "rejected AddClip still mutated the project";
    }
    Clip audio_only = clip;
    audio_only.id = "smoke-c3";
    audio_only.timeline_start = 10.0;
    const MediaBounds audio_bounds{60.0, false};
    if (AddClip(project, audio_only, audio_bounds, nullptr)) {
        return "AddClip placed audio-only media on a video track";
    }

    if (!MoveClip(project, "smoke-c1", 10.0, media, &err) ||
        FindClip(project, "smoke-c1")->timeline_start != 10.0) {
        return "MoveClip failed: " + err;
    }
    if (!SplitClip(project, "smoke-c1", 12.0, "smoke-c1b", &err) ||
        project.clips.size() != 2) {
        return "SplitClip failed: " + err;
    }
    Marker marker;
    marker.time = 3.0;
    marker.name = "smoke";
    if (!AddMarker(project, marker, &err) ||
        !SetWorkArea(project, 1.0, 4.0, &err)) {
        return "marker/work-area op failed: " + err;
    }
    if (project.duration() != 15.0) {
        return "project duration mismatch after edits";
    }

    // Transition junction-handle math: the centered duration clamps
    // to each endpoint's own span AND its available media handles.
    // smoke-c1 [10,12) and smoke-c1b [12,15) are adjacent on V1.
    if (!AddTransition(project, "smoke-c1", "smoke-c1b",
                       Transition::Type::Crossfade, 0.5, &err)) {
        return "AddTransition failed: " + err;
    }
    {
        const Transition& tr = project.transitions.back();
        // Unbounded media handles -> the clip-span bound rules:
        // duration <= 2*min(2s, 3s) = 4s.
        const MediaBounds unknown{};
        const double span_limit =
            TransitionDurationLimit(project, tr, unknown, unknown);
        if (std::fabs(span_limit - 4.0) > 1e-6) {
            return "span-bound transition limit was " +
                   std::to_string(span_limit);
        }
        // 60s media: from's tail handle (60-2=58s) is slack; to's head
        // handle is its 2s in_point -> 4s. Same bound, different side.
        const MediaBounds long_media{60.0, true};
        const double head_limit = TransitionDurationLimit(
            project, tr, long_media, long_media);
        if (std::fabs(head_limit - 4.0) > 1e-6) {
            return "head-handle transition limit was " +
                   std::to_string(head_limit);
        }
        // Shrink the to-clip's source head: in_point 1.0 -> 2s limit,
        // now the media handle is the tighter bound than the span.
        Clip* to = FindClip(project, "smoke-c1b");
        if (to == nullptr) return "smoke-c1b missing";
        const double saved_in = to->in_point;
        to->in_point = 1.0;
        const double media_limit = TransitionDurationLimit(
            project, tr, long_media, long_media);
        to->in_point = saved_in;
        if (std::fabs(media_limit - 2.0) > 1e-6) {
            return "media-handle transition limit was " +
                   std::to_string(media_limit);
        }
    }
    // Duration retarget: valid set applies; non-positive/missing
    // endpoints are rejected without mutating.
    if (!SetTransitionDuration(project, "smoke-c1", "smoke-c1b", 2.0,
                               &err) ||
        std::fabs(project.transitions.back().duration - 2.0) > 1e-9) {
        return "SetTransitionDuration failed: " + err;
    }
    if (SetTransitionDuration(project, "smoke-c1", "smoke-c1b", 0.0,
                              nullptr) ||
        SetTransitionDuration(project, "smoke-c1", "smoke-c1b", -1.0,
                              nullptr) ||
        SetTransitionDuration(project, "smoke-c1", "no-such-clip", 1.0,
                              nullptr)) {
        return "SetTransitionDuration accepted an invalid edit";
    }
    if (std::fabs(project.transitions.back().duration - 2.0) > 1e-9) {
        return "rejected SetTransitionDuration still mutated";
    }
    return {};
}

std::string CheckTimelineHistory() {
    Project project;
    TimelineHistory history(project);
    std::string err;

    if (history.AddTrack(TrackKind::Video, "V1") != 0) {
        return "history AddTrack failed";
    }
    Clip clip;
    clip.id = "smoke-h1";
    clip.source_path = "clip.mp4";
    clip.track = 0;
    clip.duration = 4.0;
    const MediaBounds media{30.0, true};
    if (!history.AddClip(clip, media, nullptr, &err)) {
        return "history AddClip failed: " + err;
    }
    if (!history.CanUndo() || history.UndoLabel().empty()) {
        return "history did not record the add";
    }
    if (!history.Undo() || !project.clips.empty()) {
        return "Undo did not remove the clip";
    }
    if (!history.CanRedo() || !history.Redo() ||
        project.clips.size() != 1) {
        return "Redo did not restore the clip";
    }

    // Junction-handle duration drag commits as ONE undoable step —
    // consecutive duration sets on the same junction coalesce.
    std::string new_id;
    if (!history.SplitClip("smoke-h1", 2.0, &new_id, &err) ||
        new_id.empty()) {
        return "history SplitClip failed: " + err;
    }
    if (!history.AddTransition("smoke-h1", new_id,
                               Transition::Type::Crossfade, 0.5, &err)) {
        return "history AddTransition failed: " + err;
    }
    const auto trans_duration = [&]() {
        for (const auto& t : project.transitions) {
            if (t.from_clip == "smoke-h1" && t.to_clip == new_id) {
                return t.duration;
            }
        }
        return -1.0;
    };
    if (!history.SetTransitionDuration("smoke-h1", new_id, 1.2, &err) ||
        !history.SetTransitionDuration("smoke-h1", new_id, 2.0, &err)) {
        return "history SetTransitionDuration failed: " + err;
    }
    if (std::fabs(trans_duration() - 2.0) > 1e-9) {
        return "SetTransitionDuration did not apply";
    }
    // One undo restores the add-time duration (the two sets merged);
    // the next undo removes the transition itself.
    if (!history.Undo() || std::fabs(trans_duration() - 0.5) > 1e-9) {
        return "undo did not restore the pre-drag duration";
    }
    if (!history.Undo() || !project.transitions.empty()) {
        return "second undo did not remove the transition";
    }
    if (!history.Redo() || !history.Redo() ||
        std::fabs(trans_duration() - 2.0) > 1e-9) {
        return "redo did not restore the dragged duration";
    }
    return {};
}

std::string CheckSourceEdit() {
    // Headless three-point-edit path: marked source in/out resolves to
    // a Clip whose in_point/duration land through the model's
    // insert/overwrite ops — the same calls the source monitor's ,/.
    // keys dispatch (through TimelineHistory in the app).
    Project project;
    project.width = 320;
    project.height = 180;
    project.fps_num = 30;
    project.fps_den = 1;
    std::string err;
    if (AddTrack(project, TrackKind::Video, "V1") != 0) {
        return "AddTrack failed";
    }
    const MediaBounds media{20.0, true};
    Clip base;
    base.id = "base";
    base.source_path = "a.mp4";
    base.track = 0;
    base.timeline_start = 0.0;
    base.duration = 8.0;
    if (!AddClip(project, base, media, &err)) {
        return "AddClip failed: " + err;
    }

    // marks 2.0 -> 5.5 on a 20 s clip: resolves verbatim.
    SourceMarks marks;
    marks.in = 2.0;
    marks.out = 5.5;
    double src_in = 0.0, src_out = 0.0;
    if (!ResolveSourceRange(marks, 20.0, &src_in, &src_out) ||
        src_in != 2.0 || src_out != 5.5) {
        return "ResolveSourceRange mis-resolved marked range";
    }
    Clip edit = MakeSourceClip("b.mp4", 0, 10.0, src_in, src_out,
                               640, 360, 320, 180);
    if (edit.in_point != 2.0 || edit.duration != 3.5) {
        return "MakeSourceClip produced the wrong range";
    }
    edit.id = "edit";
    // Insert at t=10 (past the base clip): no straddler to split.
    if (!SourceEditAt(project, edit, media, true, &err)) {
        return "insert edit failed: " + err;
    }
    if (project.clips.size() != 2 ||
        FindClip(project, "edit") == nullptr) {
        return "inserted clip missing";
    }
    // Overwrite over the base clip's middle: [2,5.5) replaces its span.
    Clip over = MakeSourceClip("c.mp4", 0, 2.0, 3.0, 6.0,
                               640, 360, 320, 180);
    over.id = "over";
    if (!SourceEditAt(project, over, media, false, &err)) {
        return "overwrite edit failed: " + err;
    }
    const Clip* placed = FindClip(project, "over");
    if (placed == nullptr || placed->in_point != 3.0 ||
        placed->duration != 3.0) {
        return "overwrote clip has the wrong source range";
    }
    // Unmarked resolve falls back to the whole media duration.
    if (!ResolveSourceRange(SourceMarks{}, 7.0, &src_in, &src_out) ||
        src_in != 0.0 || src_out != 7.0) {
        return "unmarked range did not span the media";
    }
    // An inverted range (out <= in) must be rejected, not placed.
    SourceMarks bad;
    bad.in = 5.0;
    bad.out = 5.0;
    if (ResolveSourceRange(bad, 20.0, &src_in, &src_out)) {
        return "empty marked range resolved";
    }
    return {};
}

// Text-based editing: transcript word spans -> clip source mapping ->
// timeline range -> history_.LiftRange extract. Fully headless — the
// "transcript" is synthesized spans, no whisper/audio involved.
std::string CheckTranscriptEditing() {
    // 1) Segment -> word expansion: text splits on whitespace, each
    // word gets a proportional share of the segment's time span, and
    // word boundaries stay inside the segment.
    std::vector<Ai::TranscriptSegment> segments = {
        {0.0, 4.0, "hello brave new world"},   // 4 words, ~1s each
        {5.0, 6.0, "a bb"},                    // 2 words, 1:2 split
    };
    const auto words = TranscriptWordsFromSegments(segments);
    if (words.size() != 6) {
        return "TranscriptWordsFromSegments produced " +
               std::to_string(words.size()) + " words, want 6";
    }
    if (!words[0].segment_start || !words[4].segment_start ||
        words[1].segment_start || words[5].segment_start) {
        return "segment_start flags are wrong";
    }
    if (std::fabs(words[0].src_t0 - 0.0) > 1e-9 ||
        std::fabs(words[3].src_t1 - 4.0) > 1e-9 ||
        std::fabs(words[4].src_t0 - 5.0) > 1e-9 ||
        std::fabs(words[5].src_t1 - 6.0) > 1e-9) {
        return "word spans do not cover their segments";
    }
    // "a bb" -> 'a' gets 1/3 of the second, 'bb' the rest.
    if (std::fabs((words[4].src_t1 - words[4].src_t0) -
                  (1.0 / 3.0)) > 1e-9) {
        return "word time share is not proportional to length";
    }

    // 2) Clip source->timeline mapping: clip at tl 10, in_point 2,
    // duration 4 @ rate 1 consumes source [2,6).
    Clip clip;
    clip.id = "tr-clip";
    clip.source_path = "media.mp4";
    clip.source.kind = SourceKind::Media;
    clip.timeline_start = 10.0;
    clip.in_point = 2.0;
    clip.duration = 4.0;
    if (std::fabs(SourceToTimeline(clip, 2.5) - 10.5) > 1e-9 ||
        !std::isnan(SourceToTimeline(clip, 1.0)) ||
        !std::isnan(SourceToTimeline(clip, 7.0))) {
        return "SourceToTimeline mapping is wrong";
    }
    // A text selection spanning source [2.5, 5.5) -> tl [10.5, 13.5);
    // a selection outside the clip's consumed span must not map.
    double tl0 = -1.0, tl1 = -1.0;
    if (!SourceRangeToTimeline(clip, 2.5, 5.5, &tl0, &tl1) ||
        std::fabs(tl0 - 10.5) > 1e-9 ||
        std::fabs(tl1 - 13.5) > 1e-9) {
        return "SourceRangeToTimeline mis-mapped the selection";
    }
    if (SourceRangeToTimeline(clip, 0.0, 1.0, &tl0, &tl1)) {
        return "out-of-clip source range still mapped";
    }
    // Clamped intersection: [5.0, 9.0) intersects consumed [2,6) as
    // [5,6) -> tl [13,14).
    if (!SourceRangeToTimeline(clip, 5.0, 9.0, &tl0, &tl1) ||
        std::fabs(tl0 - 13.0) > 1e-9 ||
        std::fabs(tl1 - 14.0) > 1e-9) {
        return "range clamp to clip span is wrong";
    }

    // 3) The mapped range drives the model-level extract the panel's
    // "Ripple delete" issues: history_.LiftRange(close_gap=true)
    // splits the spanner and shifts followers — undo restores all.
    Project project;
    TimelineHistory history(project);
    std::string err;
    if (history.AddTrack(TrackKind::Video, "V1") != 0) {
        return "history AddTrack failed";
    }
    const MediaBounds media{60.0, true};
    Clip a = clip;
    if (!history.AddClip(a, media, nullptr, &err)) {
        return "AddClip a failed: " + err;
    }
    Clip b = clip;
    b.id = "tr-tail";
    b.timeline_start = 16.0;
    b.duration = 2.0;
    if (!history.AddClip(b, media, nullptr, &err)) {
        return "AddClip b failed: " + err;
    }
    // Extract tl [10.5, 13.5) — the same range the panel computed for
    // the "selection" above. Clip a splits; tail shifts left by 3.
    if (!history.LiftRange(10.5, 13.5, true, &err)) {
        return "LiftRange failed: " + err;
    }
    const Clip* tail = FindClip(project, "tr-tail");
    if (tail == nullptr || std::fabs(tail->timeline_start - 13.0) > 1e-9) {
        return "extract did not shift the follower clip";
    }
    // Clip a's remains: [10,10.5) + [10.5,11) — two 0.5 s pieces
    // before the tail's new start at 13.
    int pieces = 0;
    double covered = 0.0;
    for (const Clip& c : project.clips) {
        if (c.track == 0 && c.timeline_start < 13.0) {
            ++pieces;
            covered += c.duration;
        }
    }
    if (pieces != 2 || std::fabs(covered - 1.0) > 1e-9) {
        return "extract left the wrong clip pieces behind";
    }
    if (!history.Undo()) return "LiftRange undo failed";
    if (project.clips.size() != 2 ||
        std::fabs(FindClip(project, "tr-clip")->timeline_start -
                  10.0) > 1e-9) {
        return "undo did not restore the pre-extract project";
    }

    // 4) Per-media cache: save/load round-trips spans and rejects a
    // size-mismatched (replaced) media file.
    const auto dir = SmokeTempDir() / "transcript_cache";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto media_path = dir / "talk.wav";
    {
        std::ofstream m(media_path, std::ios::binary | std::ios::trunc);
        m.write("0123456789", 10);   // 10-byte stand-in media
    }
    const std::string media_utf8 = Utf8Path(media_path);
    const std::string key = TranscriptCacheKey(media_utf8);
    if (key.size() != 16) return "cache key is not a 16-hex id";
    const auto json_path = dir / (key + ".json");
    if (!SaveTranscriptCache(Utf8Path(json_path), media_utf8,
                             segments)) {
        return "SaveTranscriptCache failed";
    }
    std::vector<Ai::TranscriptSegment> loaded;
    if (!LoadTranscriptCache(Utf8Path(json_path), media_utf8,
                             &loaded) ||
        loaded.size() != segments.size() ||
        loaded[0].text != segments[0].text) {
        return "LoadTranscriptCache round-trip failed";
    }
    // Grow the file -> the key and the size check both move on.
    {
        std::ofstream m(media_path,
                        std::ios::binary | std::ios::app);
        m.write("x", 1);
    }
    if (TranscriptCacheKey(media_utf8) == key) {
        return "cache key ignored the media size";
    }
    if (LoadTranscriptCache(Utf8Path(json_path), media_utf8,
                            &loaded)) {
        return "stale (size-mismatched) cache entry was served";
    }
    return {};
}

// Animated captions (captions.h): real whisper word timings ->
// word-level clip generation per preset + the karaoke style tokens
// the renderer animates against clip-local time.
std::string CheckCaptions() {
    // Real token timings ride TranscriptSegment::words straight
    // through — no proportional redistribution.
    std::vector<Ai::TranscriptSegment> timed = {
        {0.0, 2.0, "one two",
         {{0.1, 0.4, "one"}, {0.9, 1.8, "two"}}},
    };
    const auto timed_words = TranscriptWordsFromSegments(timed);
    if (timed_words.size() != 2 ||
        std::fabs(timed_words[0].src_t0 - 0.1) > 1e-9 ||
        std::fabs(timed_words[1].src_t1 - 1.8) > 1e-9 ||
        !timed_words[0].segment_start) {
        return "real word timings were not used verbatim";
    }

    // Bound media clip: tl 10, in_point 0, rate 1.
    Clip bound;
    bound.id = "cap-src";
    bound.source_path = "m.mp4";
    bound.source.kind = SourceKind::Media;
    bound.timeline_start = 10.0;
    bound.in_point = 0.0;
    bound.duration = 60.0;

    std::vector<Ai::TranscriptSegment> segments = {
        {0.0, 4.0, "hello brave new world"},   // 4 words
        {5.0, 6.0, "a bb"},                    // 2 words
    };
    const auto words = TranscriptWordsFromSegments(segments);

    CaptionStyle style;
    // Classic — one clip per segment, flat style.
    style.preset = CaptionStyle::Preset::Classic;
    style.animate = false;
    const auto clips =
        BuildCaptionClips(words, bound, 0.0, 10.0, 3, style);
    if (clips.size() != 2) {
        return "classic preset made " + std::to_string(clips.size()) +
               " clips, want 2";
    }
    if (std::fabs(clips[0].timeline_start - 10.0) > 1e-9 ||
        std::fabs(clips[0].duration - 4.0) > 1e-9 ||
        std::fabs(clips[1].timeline_start - 15.0) > 1e-9 ||
        clips[0].track != 3) {
        return "classic clip mapping is wrong";
    }
    const ClipTextStyle classic_style =
        ParseClipTextStyle(clips[0].source.param);
    if (classic_style.karaoke ||
        classic_style.text != "hello brave new world" ||
        classic_style.size_px != 56) {
        return "classic caption style param is wrong";
    }
    // Selection filtering: only the second segment intersects
    // [5,7) -> exactly one clip.
    if (BuildCaptionClips(words, bound, 5.0, 7.0, 3, style).size() !=
        1) {
        return "source-range filter kept wrong segments";
    }

    // Karaoke — one clip per segment carrying a clip-local word span
    // table; word indices are positional over the joined text.
    style.preset = CaptionStyle::Preset::Karaoke;
    const auto kclips =
        BuildCaptionClips(words, bound, 0.0, 10.0, 3, style);
    if (kclips.size() != 2) {
        return "karaoke preset made " +
               std::to_string(kclips.size()) + " clips, want 2";
    }
    const ClipTextStyle ks =
        ParseClipTextStyle(kclips[0].source.param);
    if (!ks.karaoke || ks.word_times.size() != 4) {
        return "karaoke style lost its word span table";
    }
    // Chained spans: word i+1 starts where word i ended (proportional
    // distribution is gapless).
    if (ks.word_times[0].t0 != 0.0f ||
        ks.word_times[3].t1 < 3.9f ||
        std::fabs(ks.word_times[1].t0 - ks.word_times[0].t1) >
            0.01f) {
        return "karaoke word spans do not chain";
    }
    if (kclips[0].source.param.find("kact=") == std::string::npos ||
        kclips[0].source.param.find("kwt=") == std::string::npos) {
        return "karaoke tokens missing from clip param";
    }

    // WordPop — one clip per word, pop keyframes on each.
    style.preset = CaptionStyle::Preset::WordPop;
    style.words_per_clip = 1;
    style.animate = true;
    const auto pclips =
        BuildCaptionClips(words, bound, 0.0, 10.0, 3, style);
    if (pclips.size() != 6) {
        return "wordpop preset made " +
               std::to_string(pclips.size()) + " clips, want 6";
    }
    const ClipTextStyle ps =
        ParseClipTextStyle(pclips[0].source.param);
    if (ps.text != "hello" ||
        pclips[0].keyframes.count(KeyProp::Scale) == 0 ||
        pclips[0].keyframes.count(KeyProp::Opacity) == 0 ||
        std::fabs(pclips[0].timeline_start - 10.0) > 1e-9) {
        return "wordpop clip shape is wrong";
    }
    // Chunking: 2 words per clip -> 2 clips for the 4-word segment.
    style.words_per_clip = 2;
    if (BuildCaptionClips(words, bound, 0.0, 4.5, 3, style).size() !=
        2) {
        return "word chunking is wrong";
    }

    // The karaoke render is time-variant: identical style, different
    // clip-local times -> different pixels (both rasterizers honor
    // the buckets).
    const ClipTextStyle anim = ParseClipTextStyle(
        "one two | size=24 karaoke=1 kact=#FF0000 "
        "kwt=0.1-0.5,0.5-1.0");
    if (!anim.karaoke || anim.word_times.size() != 2) {
        return "kwt token did not parse";
    }
    video::Frame fa, fb, fc;
    if (!RenderClipText(anim, 200, &fa, 0.0) ||
        !RenderClipText(anim, 200, &fb, 0.2) ||
        !RenderClipText(anim, 200, &fc, 0.7)) {
        return "karaoke frame render failed";
    }
    const auto same_pixels = [](const video::Frame& a,
                                const video::Frame& b) {
        return a.DataSize() == b.DataSize() &&
               std::memcmp(a.Data(), b.Data(), a.DataSize()) == 0;
    };
    if (same_pixels(fa, fb) || same_pixels(fb, fc)) {
        return "karaoke render did not vary with clip-local time";
    }

    // Transcript cache v2 round-trips the word timings.
    const auto dir = SmokeTempDir() / "transcript_cache_words";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto media_path = dir / "talk.wav";
    {
        std::ofstream m(media_path,
                        std::ios::binary | std::ios::trunc);
        m.write("0123456789", 10);
    }
    const std::string media_utf8 = Utf8Path(media_path);
    const auto wjson_path =
        dir / (TranscriptCacheKey(media_utf8) + ".json");
    if (!SaveTranscriptCache(Utf8Path(wjson_path), media_utf8,
                             timed)) {
        return "SaveTranscriptCache(v2) failed";
    }
    std::vector<Ai::TranscriptSegment> wloaded;
    if (!LoadTranscriptCache(Utf8Path(wjson_path), media_utf8,
                             &wloaded) ||
        wloaded.size() != 1 || wloaded[0].words.size() != 2 ||
        std::fabs(wloaded[0].words[1].t1 - 1.8) > 1e-9) {
        return "cached word timings did not round-trip";
    }
    return {};
}

// Ai::TranscribeMaxSeconds (ai/whisper_transcribe.h) — the named
// bound that replaced the hard-coded 10-minute PCM cap. The bound
// itself is kept on purpose: ExtractMonoPcm materializes the whole
// span (~3.7 MiB/min at 16 kHz mono) and whisper walks it in one
// job, so the cap bounds memory + worker residency. Default 60 min;
// XER_TRANSCRIBE_MAX_MINUTES overrides it, <= 0 un-caps, and an
// unparseable value must fall back — not silently un-cap.
std::string CheckTranscribeCap() {
    // Portable env helpers — POSIX setenv/unsetenv don't exist in the
    // UCRT; _putenv_s is the copying equivalent ("" value unsets).
    const auto set_env = [](const char* name, const char* value) {
#ifdef _WIN32
        _putenv_s(name, value);
#else
        setenv(name, value, 1);
#endif
    };
    const auto unset_env = [](const char* name) {
#ifdef _WIN32
        _putenv_s(name, "");
#else
        unsetenv(name);
#endif
    };
    const char* prev = std::getenv("XER_TRANSCRIBE_MAX_MINUTES");
    const std::string saved = prev != nullptr ? prev : "";
    const auto check = [&]() -> std::string {
        unset_env("XER_TRANSCRIBE_MAX_MINUTES");
        if (Ai::TranscribeMaxSeconds() != 3600.0) {
            return "default transcribe cap is not 60 minutes";
        }
        set_env("XER_TRANSCRIBE_MAX_MINUTES", "5");
        if (Ai::TranscribeMaxSeconds() != 300.0) {
            return "env override (minutes) not honored";
        }
        set_env("XER_TRANSCRIBE_MAX_MINUTES", "0");
        if (Ai::TranscribeMaxSeconds() != 0.0) {
            return "zero override did not un-cap the decode";
        }
        set_env("XER_TRANSCRIBE_MAX_MINUTES", "not-a-number");
        if (Ai::TranscribeMaxSeconds() != 3600.0) {
            return "unparseable override did not fall back to default";
        }
        return {};
    };
    const std::string result = check();
    // Restore whatever the runner had — the suite runs in-process.
    if (saved.empty()) {
        unset_env("XER_TRANSCRIBE_MAX_MINUTES");
    } else {
        set_env("XER_TRANSCRIBE_MAX_MINUTES", saved.c_str());
    }
    return result;
}

std::string CheckKeyboardMap() {
    const auto& shortcuts = EditorShortcuts();
    if (shortcuts.size() < 5) {
        return "shortcut table suspiciously small";
    }
    for (const auto& entry : shortcuts) {
        if (entry.group.empty() || entry.keys.empty() ||
            entry.action.empty()) {
            return "shortcut row has an empty field";
        }
    }
    return {};
}

std::string CheckExportPresets() {
    const auto presets = BuiltinPresets();
    if (presets.size() < 2) {
        return "too few builtin export presets";
    }
    ExportOptions options;
    ApplyPreset(presets.front(), &options);
    if (options.video_codec != presets.front().video_codec ||
        options.video_bit_rate != presets.front().video_bit_rate ||
        options.audio_codec != presets.front().audio_codec) {
        return "ApplyPreset did not stamp the preset fields";
    }

    const std::string path =
        Utf8Path(SmokeTempDir() / "export_presets.json");
    std::string err;
    if (!SavePresets(presets, path, &err)) {
        return "SavePresets failed: " + err;
    }
    std::vector<ExportPreset> loaded;
    if (!LoadPresets(path, &loaded, &err) ||
        loaded.size() != presets.size() ||
        loaded.front().name != presets.front().name) {
        return "preset round trip mismatch: " + err;
    }
    // Missing file is not an error by contract — first-run tolerance.
    std::vector<ExportPreset> none;
    if (!LoadPresets(path + ".missing", &none, nullptr) ||
        !none.empty()) {
        return "LoadPresets failed on a missing file";
    }
    return {};
}

std::string CheckGeneratedSource() {
    // BGRA: pure red parses to {0,0,255,255}; garbage falls back to
    // opaque black — both contracts are load-bearing for .xerproj
    // files in the wild.
    if (ParseMatteColor("#FF0000") !=
        std::array<std::uint8_t, 4>{0, 0, 255, 255}) {
        return "ParseMatteColor mis-parsed #FF0000";
    }
    if (ParseMatteColor("junk") !=
        std::array<std::uint8_t, 4>{0, 0, 0, 255}) {
        return "ParseMatteColor did not fall back to black";
    }

    video::Frame frame;
    Clip bars = MakeGeneratedClip("bars", 0, 0.0, 1.0,
                                  SourceKind::ColorBars, "smpte75");
    if (!GenerateSourceFrame(bars, 0.0, 160, 90, &frame) ||
        !frame.IsValid() || frame.Width() != 160 ||
        frame.Height() != 90) {
        return "ColorBars frame generation failed";
    }
    Clip title = MakeGeneratedClip("title", 0, 0.0, 1.0,
                                   SourceKind::Text, "Smoke | size=24");
    video::Frame text_frame;
    if (!GenerateSourceFrame(title, 0.0, 160, 90, &text_frame) ||
        !text_frame.IsValid()) {
        return "Text frame generation failed";
    }
    return {};
}

// Extended text-effect style set (text_style.h): a fully styled text
// clip must render non-empty pixels, the param serializer must round
// trip through the parser, and — when the build links Skia — the
// system font catalog must enumerate at least one family.
std::string CheckTextStyleExt() {
    Clip styled = MakeGeneratedClip(
        "styled", 0, 0.0, 1.0, SourceKind::Text,
        "Smoke Extended | font=Arial weight=700 italic=1 underline=1 "
        "size=28 tracking=1.5 align=center valign=middle x=4 y=2 "
        "w=300 h=80 radius=8 color=#FF8800FF opacity=0.95 outline=1 "
        "outline_color=#000000FF bg=#20202080 shadow=1 shadow_x=3 "
        "shadow_y=3 shadow_blur=2 shadow_color=#000000AA baseline=0");
    video::Frame styled_frame;
    if (!GenerateSourceFrame(styled, 0.0, 320, 180, &styled_frame) ||
        !styled_frame.IsValid()) {
        return "extended text clip failed to generate";
    }
    const bool any_pixels =
        std::any_of(styled_frame.Data(),
                    styled_frame.Data() + styled_frame.DataSize(),
                    [](std::uint8_t byte) { return byte != 0; });
    if (!any_pixels) {
        return "extended text clip rendered fully transparent";
    }
    // ...versus an empty text clip, which stays a 1x1 zero frame.
    Clip empty = MakeGeneratedClip("empty", 0, 0.0, 1.0,
                                   SourceKind::Text, "");
    video::Frame empty_frame;
    if (!GenerateSourceFrame(empty, 0.0, 320, 180, &empty_frame) ||
        !empty_frame.IsValid()) {
        return "empty text clip failed to generate";
    }
    if (empty_frame.DataSize() == styled_frame.DataSize() &&
        std::memcmp(empty_frame.Data(), styled_frame.Data(),
                    empty_frame.DataSize()) == 0) {
        return "styled text renders identically to empty text";
    }

    // Parse -> Serialize -> Parse round trip on every new field.
    const ClipTextStyle a = ParseClipTextStyle(styled.source.param);
    const ClipTextStyle b =
        ParseClipTextStyle(SerializeClipTextStyle(a));
    if (b.text != a.text || b.font_family != a.font_family ||
        b.font_weight != a.font_weight || b.italic != a.italic ||
        b.underline != a.underline || b.strike != a.strike ||
        b.size_px != a.size_px ||
        std::fabs(b.letter_spacing - a.letter_spacing) > 0.01f ||
        std::fabs(b.line_spacing - a.line_spacing) > 0.01f ||
        b.align != a.align || b.valign != a.valign ||
        std::fabs(b.pos_x - a.pos_x) > 0.01f ||
        std::fabs(b.pos_y - a.pos_y) > 0.01f ||
        std::fabs(b.box_w - a.box_w) > 0.01f ||
        std::fabs(b.box_h - a.box_h) > 0.01f ||
        std::fabs(b.corner_radius - a.corner_radius) > 0.01f ||
        std::fabs(b.rotate_deg - a.rotate_deg) > 0.01f ||
        std::fabs(b.baseline_px - a.baseline_px) > 0.01f ||
        b.color != a.color ||
        std::fabs(b.fill_opacity - a.fill_opacity) > 0.01f ||
        std::fabs(b.outline_px - a.outline_px) > 0.01f ||
        b.outline_color != a.outline_color || b.bg_color != a.bg_color ||
        b.shadow_explicit != a.shadow_explicit ||
        std::fabs(b.shadow_x - a.shadow_x) > 0.01f ||
        std::fabs(b.shadow_y - a.shadow_y) > 0.01f ||
        std::fabs(b.shadow_blur - a.shadow_blur) > 0.01f ||
        b.shadow_color != a.shadow_color) {
        return "text style round trip mismatch: " +
               SerializeClipTextStyle(b);
    }
    // A family name with spaces must survive the token grammar.
    const ClipTextStyle spaced = ParseClipTextStyle(
        "T | font=Segoe%20UI weight=400");
    if (spaced.font_family != "Segoe UI") {
        return "percent-encoded font family mis-decoded: " +
               spaced.font_family;
    }

    if (FontCatalog::Available() && FontCatalog::FamilyCount() <= 0) {
        return "font catalog enumerated zero families";
    }
    std::fprintf(stderr, "  font catalog: %d families (skia %s)\n",
                 FontCatalog::FamilyCount(),
                 FontCatalog::Available() ? "on" : "off");
    return {};
}

std::string CheckCompositorRender() {
    Project project = MakeRenderProject(160, 90, 15);
    Compositor compositor;
    std::string err;
    if (!compositor.Init(project, {}, &err)) {
        return "Compositor::Init failed: " + err;
    }
    std::vector<std::uint8_t> bgra;
    const bool rendered = compositor.RenderFrameAt(0.5, &bgra, &err);
    compositor.Shutdown();
    if (!rendered) {
        return "RenderFrameAt failed: " + err;
    }
    if (bgra.size() != static_cast<std::size_t>(160) * 90 * 4) {
        return "rendered buffer has the wrong size";
    }
    const bool any_pixels =
        std::any_of(bgra.begin(), bgra.end(),
                    [](std::uint8_t byte) { return byte != 0; });
    if (!any_pixels) {
        return "rendered frame is all zeros";
    }
    return {};
}

// Named layer blend modes: every BlendMode must route through
// ApplyBlendModePixels -> MixSystem::BlendFrames and produce the W3C
// result. Expected bytes are hand-computed from the W3C formulas on a
// two-pixel fixture (tolerance 1 for float-vs-int rounding).
std::string CheckBlendModes() {
    const std::array<std::uint8_t, 4> kD = {100, 150, 200, 255};  // b,g,r,a
    const std::array<std::uint8_t, 4> kS = {50, 100, 150, 255};
    auto make = [](const std::array<std::uint8_t, 4>& px) {
        video::Frame f;
        if (!f.Allocate(1, 1, video::PixelFormat::BGRA8)) return f;
        std::memcpy(f.Data(), px.data(), 4);
        return f;
    };
    auto run = [&](BlendMode m, const std::array<std::uint8_t, 4>& s_px) {
        video::Frame d = make(kD);
        const video::Frame s = make(s_px);
        if (!ApplyBlendModePixels(m, &d, s)) return video::Frame{};
        return d;
    };
    auto expect = [](const video::Frame& f,
                     const std::array<std::uint8_t, 4>& want, int tol,
                     const char* what) -> std::string {
        if (!f.IsValid()) {
            return std::string(what) + ": blend returned false";
        }
        for (int c = 0; c < 4; ++c) {
            const int got = f.Data()[c];
            const int exp = want[static_cast<std::size_t>(c)];
            if (std::abs(got - exp) > tol) {
                return std::string(what) + ": channel " +
                       std::to_string(c) + " got " + std::to_string(got) +
                       " want ~" + std::to_string(exp);
            }
        }
        return {};
    };
    struct Case {
        BlendMode mode;
        std::array<std::uint8_t, 4> want;   // bytes b,g,r,a
        int tol;
        const char* name;
    };
    const Case kCases[] = {
        // Opaque-src-over-opaque-dst fixtures — the composite is exact.
        {BlendMode::Normal,     kS,                 0, "normal"},
        {BlendMode::SrcOver,    kS,                 0, "src_over"},
        {BlendMode::Src,        kS,                 0, "src"},
        {BlendMode::SrcIn,      kS,                 1, "src_in"},
        {BlendMode::SrcATop,    kS,                 1, "src_atop"},
        {BlendMode::Dst,        kD,                 0, "dst"},
        {BlendMode::DstIn,      kD,                 1, "dst_in"},
        {BlendMode::DstATop,    kD,                 1, "dst_atop"},
        {BlendMode::Clear,      {0, 0, 0, 0},       0, "clear"},
        {BlendMode::SrcOut,     {0, 0, 0, 0},       1, "src_out"},
        {BlendMode::DstOut,     {0, 0, 0, 0},       1, "dst_out"},
        {BlendMode::Xor,        {0, 0, 0, 0},       1, "xor"},
        {BlendMode::Add,        {150, 250, 255, 255}, 1, "add"},
        {BlendMode::Plus,       {150, 250, 255, 255}, 1, "plus"},
        {BlendMode::Multiply,   {20, 59, 118, 255}, 1, "multiply"},
        {BlendMode::Modulate,   {20, 59, 118, 255}, 1, "modulate"},
        {BlendMode::Screen,     {130, 191, 232, 255}, 1, "screen"},
        {BlendMode::Overlay,    {39, 127, 210, 255},  1, "overlay"},
        {BlendMode::Darken,     {50, 100, 150, 255}, 0, "darken"},
        {BlendMode::Lighten,    {100, 150, 200, 255}, 0, "lighten"},
        {BlendMode::ColorDodge, {124, 247, 255, 255}, 1, "color_dodge"},
        {BlendMode::ColorBurn,  {0, 0, 161, 255},  1, "color_burn"},
        {BlendMode::HardLight,  {39, 118, 210, 255}, 1, "hard_light"},
        {BlendMode::SoftLight,  {63, 137, 205, 255}, 1, "soft_light"},
        {BlendMode::Difference, {50, 50, 50, 255}, 1, "difference"},
        {BlendMode::Exclusion,  {111, 132, 115, 255}, 1, "exclusion"},
        {BlendMode::Hue,        {100, 150, 200, 255}, 1, "hue"},
        {BlendMode::Saturation, {100, 150, 200, 255}, 1, "saturation"},
        {BlendMode::Color,      {100, 150, 200, 255}, 1, "color"},
        {BlendMode::Luminosity, {50, 100, 150, 255},  1, "luminosity"},
    };
    for (const Case& c : kCases) {
        const std::string fail =
            expect(run(c.mode, kS), c.want, c.tol, c.name);
        if (!fail.empty()) {
            return fail;
        }
    }
    // Translucent source: src-over alpha must blend to a=255 over an
    // opaque backdrop with weighted color.
    const std::array<std::uint8_t, 4> kHalf = {50, 100, 150, 128};
    const video::Frame translucent = run(BlendMode::SrcOver, kHalf);
    const std::string fail = expect(translucent, {75, 125, 175, 255}, 1,
                                    "translucent src_over");
    if (!fail.empty()) {
        return fail;
    }
    return {};
}
// through ProjectStore, the program frame renders through the
// headless Compositor and lands on disk as a PNG via
// video::FrameExporter — the file must carry the PNG magic plus an
// IHDR matching the canvas size.
std::string CheckScreenshotPng() {
    Project project = MakeRenderProject(160, 90, 15);
    const std::string proj_path =
        Utf8Path(SmokeTempDir() / "shot_project.xerproj");
    std::string err;
    if (!ProjectStore::Save(project, proj_path, &err)) {
        return "project save failed: " + err;
    }
    Project loaded;
    if (!ProjectStore::Load(proj_path, &loaded, &err)) {
        return "project reload failed: " + err;
    }
    Compositor compositor;
    if (!compositor.Init(loaded, {}, &err)) {
        return "Compositor::Init failed: " + err;
    }
    std::vector<std::uint8_t> bgra;
    const bool rendered = compositor.RenderFrameAt(0.5, &bgra, &err);
    compositor.Shutdown();
    if (!rendered) {
        return "RenderFrameAt failed: " + err;
    }
    video::Frame frame;
    if (!frame.Allocate(160, 90, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    std::memcpy(frame.Data(), bgra.data(), bgra.size());
    const std::string png_path =
        Utf8Path(SmokeTempDir() / "shot_project.png");
    video::FrameExporter exporter;
    if (!exporter.ToFile(png_path, frame)) {
        return "PNG export failed";
    }
    std::ifstream in(Path::FromUtf8(png_path),
                     std::ios::binary | std::ios::ate);
    if (!in) {
        return "PNG missing after export";
    }
    const auto size = in.tellg();
    if (size < 64) {   // header alone is 33 bytes; bars need data too
        return "PNG suspiciously small (" +
               std::to_string(static_cast<long long>(size)) + " bytes)";
    }
    in.seekg(0);
    std::uint8_t header[24] = {};
    in.read(reinterpret_cast<char*>(header), sizeof(header));
    static const std::uint8_t kMagic[8] = {0x89, 'P', 'N', 'G',
                                           0x0D, 0x0A, 0x1A, 0x0A};
    if (in.gcount() != static_cast<std::streamsize>(sizeof(header)) ||
        std::memcmp(header, kMagic, 8) != 0) {
        return "PNG magic mismatch";
    }
    // Bytes 8..11 = IHDR length (13 BE), 12..15 = "IHDR",
    // 16..23 = width/height big-endian.
    const auto be32 = [](const std::uint8_t* p) {
        return (static_cast<std::uint32_t>(p[0]) << 24) |
               (static_cast<std::uint32_t>(p[1]) << 16) |
               (static_cast<std::uint32_t>(p[2]) << 8) |
               static_cast<std::uint32_t>(p[3]);
    };
    if (be32(header + 8) != 13 ||
        std::memcmp(header + 12, "IHDR", 4) != 0 ||
        be32(header + 16) != 160 || be32(header + 20) != 90) {
        return "IHDR dimensions mismatch";
    }
    return {};
}

// `ui_screenshot_diff` — pixel-diff regression for the --screenshot
// pipeline. SCOPE NOTE (determinism): the diff covers the program-
// frame path only — ProjectStore -> Compositor -> FrameExporter PNG
// -> FFmpeg decode -> per-pixel compare. The full `--ui` chrome
// capture is deliberately out of scope: it lives exe-side (the
// core lib cannot link XER_UI_Core) and rasterizes fonts, panels and
// toasts whose output varies with the host's text stack — far too
// machine-dependent for a checked-in baseline. The program frame is
// fully procedural (SMPTE-75 generated bars on a fixed 1280x720
// canvas at t = 0.5, mid-clip), so it renders identically every run;
// the tolerance below absorbs codec/rasterizer-version drift only —
// content changes always exceed it.
//
// Baseline: tools/video_editor/tests/baselines/ui_default.png
// (located via SmokeBaselineDir; XER_VE_BASELINE_DIR overrides).
// A missing baseline is WRITTEN and the check passes — the first
// run establishes it; XER_VE_UPDATE_BASELINE=1 force-refreshes.
std::string CheckUiScreenshotDiff() {
    if (!FFmpeg::IsAvailable()) {
        return "ffmpeg bridge unavailable";
    }
    const std::filesystem::path baseline_dir = SmokeBaselineDir();
    if (baseline_dir.empty()) {
        return "tools/video_editor/tests/baselines not located "
               "(set XER_VE_BASELINE_DIR)";
    }
    const std::filesystem::path baseline =
        baseline_dir / "ui_default.png";

    // Same steps as RunScreenshotProgram in main.cc: save -> load ->
    // compositor -> RenderFrameAt -> PNG via FrameExporter.
    Project project = MakeRenderProject(1280, 720, 30);
    const std::string proj_path =
        Utf8Path(SmokeTempDir() / "diff_project.xerproj");
    std::string err;
    if (!ProjectStore::Save(project, proj_path, &err)) {
        return "project save failed: " + err;
    }
    Project loaded;
    if (!ProjectStore::Load(proj_path, &loaded, &err)) {
        return "project reload failed: " + err;
    }
    Compositor compositor;
    if (!compositor.Init(loaded, {}, &err)) {
        return "Compositor::Init failed: " + err;
    }
    std::vector<std::uint8_t> bgra;
    const bool rendered = compositor.RenderFrameAt(0.5, &bgra, &err);
    compositor.Shutdown();
    if (!rendered) {
        return "RenderFrameAt failed: " + err;
    }
    const bool any_pixels =
        std::any_of(bgra.begin(), bgra.end(),
                    [](std::uint8_t byte) { return byte != 0; });
    if (!any_pixels) {
        return "rendered frame is all zeros";
    }
    video::Frame frame;
    if (!frame.Allocate(1280, 720, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    std::memcpy(frame.Data(), bgra.data(), bgra.size());
    const std::string shot_path =
        Utf8Path(SmokeTempDir() / "ui_default_actual.png");
    video::FrameExporter exporter;
    if (!exporter.ToFile(shot_path, frame)) {
        return "PNG export failed";
    }

    std::error_code ec;
    const bool have_baseline =
        std::filesystem::exists(baseline, ec) &&
        std::filesystem::file_size(baseline, ec) > 0;
    const char* update_env = std::getenv("XER_VE_UPDATE_BASELINE");
    const bool force_update =
        update_env != nullptr &&
        (std::string_view(update_env) == "1" ||
         std::string_view(update_env) == "true");
    if (!have_baseline || force_update) {
        std::filesystem::create_directories(baseline_dir, ec);
        if (!std::filesystem::copy_file(
                Path::FromUtf8(shot_path), baseline,
                std::filesystem::copy_options::overwrite_existing,
                ec)) {
            return "baseline write failed: " + ec.message();
        }
        std::fprintf(stderr,
                     "  ui_screenshot_diff: baseline %s -> %s\n",
                     force_update ? "refreshed" : "written",
                     Utf8Path(baseline).c_str());
        return {};
    }

    std::vector<std::uint8_t> actual_rgb, base_rgb;
    int aw = 0, ah = 0, bw = 0, bh = 0;
    if (!DecodePngToRgb8(shot_path, &actual_rgb, &aw, &ah, &err)) {
        return "actual decode failed: " + err;
    }
    if (!DecodePngToRgb8(Utf8Path(baseline), &base_rgb, &bw, &bh,
                         &err)) {
        return "baseline decode failed: " + err;
    }
    if (aw != bw || ah != bh) {
        return "size mismatch: actual " + std::to_string(aw) + "x" +
               std::to_string(ah) + " vs baseline " +
               std::to_string(bw) + "x" + std::to_string(bh);
    }
    // Tolerance: mean |delta| < 4.0 per channel-byte AND <1% of
    // pixels differ by >16 on any channel. PNG is lossless, so a
    // healthy run diffs at ~0; the slack only absorbs FFmpeg-version
    // pixel-format/dither drift, never content changes.
    std::uint64_t sum = 0;
    std::size_t hot = 0;
    const std::size_t pixels = static_cast<std::size_t>(aw) * ah;
    for (std::size_t i = 0; i < pixels; ++i) {
        int worst = 0;
        for (int c = 0; c < 3; ++c) {
            const int d = std::abs(
                static_cast<int>(actual_rgb[3 * i + c]) -
                static_cast<int>(base_rgb[3 * i + c]));
            worst = std::max(worst, d);
            sum += static_cast<std::uint64_t>(d);
        }
        if (worst > 16) ++hot;
    }
    const double mean =
        static_cast<double>(sum) / static_cast<double>(pixels * 3);
    const double hot_frac = static_cast<double>(hot) / pixels;
    if (mean >= 4.0 || hot_frac >= 0.01) {
        char stats[96];
        std::snprintf(stats, sizeof(stats),
                      "mean=%.3f hot=%.2f%%", mean, hot_frac * 100.0);
        return std::string("diff too large: ") + stats +
               " (baseline " + Utf8Path(baseline) +
               "; set XER_VE_UPDATE_BASELINE=1 to refresh)";
    }
    return {};
}


// Curve easings + glass/lens kernels: new KeyEase curves must land on
// their endpoints (Bounce/Elastic/Back overshoot mid-span only); the
// refraction/DOF kernels must visibly move pixels on a bars frame.
std::string CheckCurvesAndLens() {
    Clip clip;
    clip.id = "curve";
    clip.duration = 4.0;
    clip.keyframes[KeyProp::Scale] = {
        {0.0, 1.0f, KeyEase::Bounce},
        {2.0, 2.0f, KeyEase::Linear},
        {4.0, 1.0f, KeyEase::Linear},
    };
    // Endpoints are exact regardless of the curve shape.
    if (std::fabs(EvaluateClipProperty(clip, KeyProp::Scale, 0.0, 1.0f) -
                  1.0f) > 1e-5f ||
        std::fabs(EvaluateClipProperty(clip, KeyProp::Scale, 2.0, 1.0f) -
                  2.0f) > 1e-5f) {
        return "eased curve missed its endpoints";
    }
    // Bounce mid-segment must sit between the key values.
    const float mid =
        EvaluateClipProperty(clip, KeyProp::Scale, 1.0, 1.0f);
    if (mid < 1.0f || mid > 2.0f) {
        return "bounce curve left the key range mid-segment";
    }
    for (KeyEase e : {KeyEase::Back, KeyEase::Elastic, KeyEase::ExpoOut,
                      KeyEase::EaseInCubic, KeyEase::EaseOutCubic}) {
        clip.keyframes[KeyProp::Scale].front().easing = e;
        const float end =
            EvaluateClipProperty(clip, KeyProp::Scale, 2.0 - 1e-9, 1.0f);
        if (std::fabs(end - 2.0f) > 0.05f) {
            return "easing does not settle on the segment end";
        }
    }

    Project project = MakeRenderProject(160, 90, 15);
    Clip* bars = &project.clips[0];
    bars->effects = {
        {"lens_sphere", {0.8f, 1.5f, 2.0f, 0.3f, 0.5f}},
        {"ribbed_glass", {16.0f, 3.0f, 0.0f, 0.3f}},
        {"bokeh_dof", {1.0f, 0.5f, 0.5f, 0.1f, 0.4f, 8.0f, 2.0f}},
    };
    Compositor compositor;
    std::string err;
    if (!compositor.Init(project, {}, &err)) {
        return "lens compositor init failed: " + err;
    }
    std::vector<std::uint8_t> fx_bgra;
    const bool rendered = compositor.RenderFrameAt(0.5, &fx_bgra, &err);
    compositor.Shutdown();
    if (!rendered) {
        return "lens frame render failed: " + err;
    }

    project.clips[0].effects.clear();
    Compositor plain;
    if (!plain.Init(project, {}, &err)) {
        return "plain compositor init failed: " + err;
    }
    std::vector<std::uint8_t> plain_bgra;
    const bool plain_ok = plain.RenderFrameAt(0.5, &plain_bgra, &err);
    plain.Shutdown();
    if (!plain_ok || plain_bgra.size() != fx_bgra.size()) {
        return "reference frame failed";
    }
    std::size_t moved = 0;
    for (std::size_t i = 0; i < fx_bgra.size(); i += 4) {
        if (fx_bgra[i] != plain_bgra[i] ||
            fx_bgra[i + 1] != plain_bgra[i + 1] ||
            fx_bgra[i + 2] != plain_bgra[i + 2]) {
            ++moved;
        }
    }
    if (moved < fx_bgra.size() / 4 / 10) {
        return "lens effects moved too few pixels";
    }
    return {};
}

// Preview-quality hint: Compositor::SetPreviewQuality(<1) runs the
// heavy glass/bokeh kernels on a downscaled frame and upsamples back
// — the result must stay close to (but not identical with) the full
// render, and at 1080p bokeh the preview pass must be measurably
// faster. Quality 1.0 must be byte-identical to the untouched
// default (the export/screenshot path depends on it).
std::string CheckPreviewQualityScale() {
    std::string err;

    // 1) Identity: quality 1.0 == never-set — byte for byte.
    {
        Project small = MakeRenderProject(160, 90, 15);
        small.clips[0].effects = {
            {"bokeh_dof", {1.0f, 0.5f, 0.5f, 0.1f, 0.4f, 8.0f, 2.0f}},
        };
        Compositor def;
        if (!def.Init(small, {}, &err)) {
            return "identity compositor init failed: " + err;
        }
        std::vector<std::uint8_t> ref;
        if (!def.RenderFrameAt(0.5, &ref, &err)) {
            return "identity reference render failed: " + err;
        }
        def.SetPreviewQuality(1.0f);
        std::vector<std::uint8_t> same;
        if (!def.RenderFrameAt(0.5, &same, &err)) {
            return "quality-1.0 render failed: " + err;
        }
        def.Shutdown();
        if (ref.size() != same.size() ||
            std::memcmp(ref.data(), same.data(), ref.size()) != 0) {
            return "SetPreviewQuality(1.0) is not pixel-identical";
        }
    }

    // 2) 1080p bokeh: preview render is faster and close-but-not-equal.
    {
        Project project = MakeRenderProject(1920, 1080, 30);
        project.clips[0].effects = {
            {"bokeh_dof", {1.0f, 0.5f, 0.5f, 0.12f, 0.3f, 18.0f, 3.0f}},
        };
        Compositor comp;
        if (!comp.Init(project, {}, &err)) {
            return "preview compositor init failed: " + err;
        }
        std::vector<std::uint8_t> full, half;
        const auto t0 = std::chrono::steady_clock::now();
        if (!comp.RenderFrameAt(0.5, &full, &err)) {
            return "full-quality render failed: " + err;
        }
        const double full_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0)
                .count();
        comp.SetPreviewQuality(0.5f);
        const auto t1 = std::chrono::steady_clock::now();
        if (!comp.RenderFrameAt(0.5, &half, &err)) {
            return "half-quality render failed: " + err;
        }
        const double half_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t1)
                .count();
        comp.Shutdown();
        if (half.size() != full.size()) {
            return "preview render changed the frame size";
        }
        // The reduced-res path must actually WIN — the whole point of
        // the hint. The ~4x expected margin makes this robust to
        // ordinary timing noise on a loaded machine.
        if (half_ms >= full_ms) {
            char buf[96];
            std::snprintf(buf, sizeof(buf),
                          "preview path no faster (full %.0f ms vs "
                          "half %.0f ms)", full_ms, half_ms);
            return buf;
        }
        // Close but not identical: resampling is lossy, so the frames
        // must differ a little; if they matched exactly the hint
        // didn't engage, and a wild divergence means a broken kernel.
        std::uint64_t sum = 0;
        for (std::size_t i = 0; i < full.size(); ++i) {
            sum += static_cast<std::uint64_t>(std::abs(
                static_cast<int>(full[i]) - static_cast<int>(half[i])));
        }
        const double mean =
            static_cast<double>(sum) / static_cast<double>(full.size());
        std::fprintf(stderr,
                     "  preview_quality: full %.0f ms, half %.0f ms, "
                     "mean|diff| %.3f/byte\n",
                     full_ms, half_ms, mean);
        if (mean <= 0.001) {
            return "preview output identical to full — hint ignored?";
        }
        if (mean > 20.0) {
            return "preview output diverged too far (mean " +
                   std::to_string(mean) + ")";
        }
    }
    return {};
}

// Effect-chain result cache (effect_frame_cache.h — the Olive-style
// hash cache wired into Compositor via CompositorOptions::frame_cache).
// Verifies, on the headless generated-bars path:
//   * a repeat render of the same clip/time/params is a cache hit and
//     byte-identical;
//   * an effect-param change produces a miss AND different pixels
//     (invalidation — stale frames are the worst bug class);
//   * a different clip-local time is a miss (time is key material);
//   * an effect-free clip stores nothing (cheap chains stay off the
//     fast path).
std::string CheckFxFrameCache() {
    auto make_project = [](float brightness) {
        Project p = MakeRenderProject(160, 90, 15);
        p.clips[0].effects = {
            {"brightness_contrast", {brightness, 1.2f}},
            {"grayscale", {}},
        };
        return p;
    };
    auto cache =
        std::make_shared<EffectFrameCache>(64ull * 1024ull * 1024ull);
    CompositorOptions opts;
    opts.frame_cache = cache;
    std::string err;

    // Pass 1: first render stores; the immediate repeat is served.
    Compositor a;
    if (!a.Init(make_project(40.0f), opts, &err)) {
        return "cache compositor A init failed: " + err;
    }
    std::vector<std::uint8_t> a1, a2;
    if (!a.RenderFrameAt(0.5, &a1, &err)) {
        return "render A1 failed: " + err;
    }
    if (!a.RenderFrameAt(0.5, &a2, &err)) {
        return "render A2 failed: " + err;
    }
    a.Shutdown();
    if (a1 != a2) {
        return "repeat render produced different pixels";
    }
    auto stats = cache->GetStats();
    if (stats.stores < 1) {
        return "post-effect frame was not stored";
    }
    // A fresh compositor on the SAME cache must hit the stored entry —
    // this is the seek/reopen case the cache exists for.
    Compositor b;
    if (!b.Init(make_project(40.0f), opts, &err)) {
        return "cache compositor B init failed: " + err;
    }
    std::vector<std::uint8_t> b1;
    if (!b.RenderFrameAt(0.5, &b1, &err)) {
        return "render B1 failed: " + err;
    }
    b.Shutdown();
    if (a1 != b1) {
        return "cache hit returned different pixels";
    }
    stats = cache->GetStats();
    if (stats.hits < 1) {
        return "shared-cache render was not a hit";
    }
    // Invalidation: same clip id, tweaked effect param -> miss + new
    // pixels under a different key.
    Compositor c;
    if (!c.Init(make_project(90.0f), opts, &err)) {
        return "cache compositor C init failed: " + err;
    }
    std::vector<std::uint8_t> c1;
    if (!c.RenderFrameAt(0.5, &c1, &err)) {
        return "render C1 failed: " + err;
    }
    c.Shutdown();
    if (a1 == c1) {
        return "param change produced identical pixels";
    }
    // Invalidation by time: identical params at a different clip-local
    // time must miss (u is key material for generated sources).
    Compositor d;
    if (!d.Init(make_project(40.0f), opts, &err)) {
        return "cache compositor D init failed: " + err;
    }
    std::vector<std::uint8_t> d1;
    if (!d.RenderFrameAt(0.7, &d1, &err)) {
        return "render D1 failed: " + err;
    }
    d.Shutdown();
    stats = cache->GetStats();
    if (stats.misses < 2) {
        return "param/time changes did not miss (misses=" +
               std::to_string(stats.misses) + ")";
    }
    // Eligibility: an effect-free clip renders without storing.
    const std::uint64_t stores_before = stats.stores;
    Project plain = MakeRenderProject(160, 90, 15);   // no effects
    Compositor e;
    if (!e.Init(plain, opts, &err)) {
        return "cache compositor E init failed: " + err;
    }
    std::vector<std::uint8_t> e1;
    if (!e.RenderFrameAt(0.5, &e1, &err)) {
        return "render E1 failed: " + err;
    }
    e.Shutdown();
    stats = cache->GetStats();
    if (stats.stores != stores_before) {
        return "effect-free clip polluted the cache";
    }
    std::fprintf(stderr,
                 "  fx_frame_cache: %llu hits %llu misses %llu stores "
                 "%llu evictions, %llu B in %llu entries\n",
                 (unsigned long long)stats.hits,
                 (unsigned long long)stats.misses,
                 (unsigned long long)stats.stores,
                 (unsigned long long)stats.evictions,
                 (unsigned long long)stats.bytes,
                 (unsigned long long)stats.entries);
    return {};
}

// Olive-style idle-time pre-render (playback/auto_cacher.{h,cc} —
// the AutoCacher blueprint in
// docs/wiki/research/2026-11-21-nle-architectures.md §4). The worker
// owns a PRIVATE compositor (the only safe seam — Compositor is
// single-consumer-thread) and fills the SHARED EffectFrameCache, so
// a playback-path render at a primed frame time is a cache hit.
// Verifies, headless on the generated-bars path:
//   * a settled seek primes a frame window (stats.done > 0, cache
//     stores grow);
//   * a fresh compositor on the same cache rendering primed frame
//     times HITS — the "playback frames become cache hits" contract;
//   * a state change (effect-param edit arrives as a re-Init)
//     produces misses + fresh stores — no stale serves;
//   * the engine wiring: PreviewEngine seeks drive OnSeek, stepped
//     playback hits FrameCacheStats, and a quality flip reschedules
//     (preview quality is key material).
std::string CheckAutoCache() {
    constexpr double kDt = 1.0 / 15.0;
    auto make_project = [](float brightness) {
        Project p;
        p.width = 160;
        p.height = 90;
        p.fps_num = 15;
        p.fps_den = 1;
        p.tracks.push_back(Track{TrackKind::Video, "V1"});
        p.tracks.push_back(Track{TrackKind::Audio, "A1"});
        Clip clip = MakeGeneratedClip("bars", 0, 0.0, 4.0,
                                      SourceKind::ColorBars, "smpte75");
        clip.effects = {
            {"brightness_contrast", {brightness, 1.2f}},
            {"grayscale", {}},
        };
        p.clips.push_back(clip);
        return p;
    };
    std::string err;
    auto cache =
        std::make_shared<EffectFrameCache>(64ull * 1024ull * 1024ull);

    // ---- phase A: direct AutoCacher priming -> playback hits ------
    {
        AutoCacher ac;
        AutoCacher::Options aco;
        aco.frame_cache = cache;
        aco.settle_seconds = 0.05;   // fast settle for the check
        if (!ac.Init(make_project(40.0f), aco, &err)) {
            return "autocache init failed: " + err;
        }
        ac.OnSeek(0.5);
        if (!ac.WaitIdle(15000)) {
            return "autocache never went idle after seek";
        }
        AutoCacher::Stats astats = ac.GetStats();
        if (astats.done < 1 || astats.queued < 1 ||
            astats.windows < 1) {
            return "autocache primed nothing (done=" +
                   std::to_string(astats.done) + ")";
        }
        auto stats = cache->GetStats();
        if (stats.stores < 1) {
            return "autocache stored no frames";
        }
        const std::uint64_t stores_after_prime = stats.stores;

        // "Playback": a fresh compositor on the same cache rendering
        // primed frame times must hit. The window around frame 7
        // (t=0.5) covered [0, 52] — render its head.
        CompositorOptions cco;
        cco.frame_cache = cache;
        Compositor playback;
        if (!playback.Init(make_project(40.0f), cco, &err)) {
            return "playback compositor init failed: " + err;
        }
        std::vector<std::uint8_t> px;
        for (int n = 8; n <= 12; ++n) {
            if (!playback.RenderFrameAt(n * kDt, &px, &err)) {
                return "playback render failed: " + err;
            }
        }
        playback.Shutdown();
        stats = cache->GetStats();
        if (stats.hits < 5) {
            return "primed frames were not hits (hits=" +
                   std::to_string(stats.hits) + ")";
        }

        // Invalidation: a param edit arrives as a re-Init snapshot —
        // the same frame times under a new state hash must MISS and
        // store fresh (never serve stale).
        if (!ac.Init(make_project(90.0f), aco, &err)) {
            return "autocache re-init failed: " + err;
        }
        ac.OnSeek(0.5);
        if (!ac.WaitIdle(15000)) {
            return "autocache never went idle after re-init";
        }
        astats = ac.GetStats();
        stats = cache->GetStats();
        if (astats.done < 1 || stats.stores <= stores_after_prime) {
            return "post-edit re-prime stored nothing new";
        }
        std::fprintf(
            stderr,
            "  auto_cache(direct): %llu windows %llu queued %llu done "
            "%llu skipped %llu cancelled %llu failed\n",
            (unsigned long long)astats.windows,
            (unsigned long long)astats.queued,
            (unsigned long long)astats.done,
            (unsigned long long)astats.skipped,
            (unsigned long long)astats.cancelled,
            (unsigned long long)astats.failed);
    }

    // ---- phase B: engine wiring (env-gated like production) -------
    if (!AutoCacher::EnabledByEnv()) {
        std::fprintf(stderr,
                     "  auto_cache(engine): skipped — "
                     "XER_VE_AUTOCACHE=0\n");
        return {};
    }
    struct NullSink : PreviewEngine::Sink {
        void OnVideoFrame(
            Render::scoped_refptr<Render::VideoFrame>) override {
            ++frames;
        }
        void OnAudioPeakLevels(float, float) override {}
        void OnPlayhead(double) override {}
        std::atomic<int> frames{0};
    } sink;
    PreviewEngine engine;
    PreviewOptions po;
    po.audio_enabled = false;   // video-only — no sink needed
    if (!engine.Init(make_project(40.0f), po, &sink, &err)) {
        return "engine init failed: " + err;
    }
    engine.Seek(1.0);
    if (!engine.WaitAutoCacheIdle(15000)) {
        return "engine autocache never went idle";
    }
    AutoCacher::Stats estats = engine.AutoCacheStats();
    if (estats.done < 1 || estats.windows < 1) {
        return "engine autocache primed nothing (done=" +
               std::to_string(estats.done) + ")";
    }
    // Stepped playback over primed frame times — each seek presents
    // the landing frame; primed frames must read as cache hits. The
    // seeks are paced one-present-at-a-time: back-to-back Seek calls
    // coalesce on seek_pending_ and only the last would render.
    const std::uint64_t hits_before = engine.FrameCacheStats().hits;
    for (int n = 15; n <= 18; ++n) {
        const int frames_before = sink.frames.load();
        engine.Seek(n * kDt);
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
        while (sink.frames.load() <= frames_before &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (sink.frames.load() <= frames_before) {
            return "seek present timed out";
        }
    }
    const std::uint64_t hits_after = engine.FrameCacheStats().hits;
    if (hits_after <= hits_before) {
        return "stepped playback produced no cache hits";
    }
    if (!engine.WaitAutoCacheIdle(15000)) {
        return "engine autocache never settled after seeks";
    }
    // Quality flip = state change: a new window must be scheduled at
    // the new tier (the old keys are unreachable).
    estats = engine.AutoCacheStats();
    const std::uint64_t windows_before = estats.windows;
    engine.SetQuality(0.5f);
    if (!engine.WaitAutoCacheIdle(15000)) {
        return "engine autocache never settled after quality flip";
    }
    estats = engine.AutoCacheStats();
    if (estats.windows <= windows_before) {
        return "quality change did not reschedule a window";
    }
    std::fprintf(stderr,
                 "  auto_cache(engine): %llu windows %llu queued "
                 "%llu done %llu skipped %llu cancelled %llu failed; "
                 "playback hits %llu->%llu\n",
                 (unsigned long long)estats.windows,
                 (unsigned long long)estats.queued,
                 (unsigned long long)estats.done,
                 (unsigned long long)estats.skipped,
                 (unsigned long long)estats.cancelled,
                 (unsigned long long)estats.failed,
                 (unsigned long long)hits_before,
                 (unsigned long long)hits_after);
    engine.Shutdown();
    return {};
}

// ---- parallel_determinism --------------------------------------------
// VeParallelRows must be byte-deterministic: every wrapped kernel writes
// disjoint output rows, so serial vs pooled dispatch must produce
// identical pixels. Renders one frame of a project exercising every
// parallel family — a crossfade transition over the cut, a feathered
// clip mask, a rotated+scaled+offset warp, a non-Normal blend mode on
// an upper layer, and two builtin per-pixel kernels — once under
// XER_VE_THREADS=1 (serial path, pool never engaged) and once under
// the full pool, then memcmps. XER_VE_THREADS is read per dispatch
// (parallel_rows.cc VeRenderThreadCount) so both configs live in one
// process; the serial pass runs FIRST so its bytes can never have been
// produced by a worker. Wall ms for both passes is printed so the
// check log shows the speedup alongside the proof.
std::string CheckParallelDeterminism() {
    const auto build = [] {
        Project project = MakeRenderProject(960, 540, 15);
        project.tracks.push_back(Track{TrackKind::Video, "V2"});
        Clip& a = project.clips[0];                    // bars [0,2)
        a.effects.push_back({"builtin:xer.fx.film_grain",
                             {30.f, 1.f, 2.f, 5.f}});
        a.effects.push_back({"grayscale", {}});
        a.transform.rotation_deg = 12.0f;
        a.transform.scale = 1.3f;
        a.transform.offset_x = 0.05f;
        a.transform.opacity = 0.9f;
        a.masks.push_back(ClipMask{});                 // feathered ellipse
        Clip b = MakeGeneratedClip("bars-b", 0, 2.0, 1.0,
                                   SourceKind::ColorBars, "smpte75");
        b.effects.push_back({"builtin:xer.fx.vignette2",
                             {1.0f, 0.5f, 0.4f, 1.0f}});
        project.clips.push_back(b);
        Transition tr;
        tr.from_clip = "bars";
        tr.to_clip = "bars-b";
        tr.type = Transition::Type::Crossfade;
        tr.duration = 1.0;
        project.transitions.push_back(tr);
        Clip top = MakeGeneratedClip("top", 2, 0.0, 3.0,
                                     SourceKind::ColorBars, "smpte75");
        top.blend_mode = BlendMode::Multiply;
        top.transform.scale = 0.6f;
        project.clips.push_back(top);
        return project;
    };
    std::string err;
    const auto render = [&build](std::vector<std::uint8_t>* out,
                                 double* ms, std::string* err) {
        const Project project = build();
        Compositor compositor;
        if (!compositor.Init(project, {}, err)) return false;
        // Warmup: lazily builds LUTs / spawns pool workers so the timed
        // pass measures steady-state dispatch.
        if (!compositor.RenderFrameAt(1.8, out, err)) return false;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = compositor.RenderFrameAt(1.8, out, err);
        *ms = std::chrono::duration<double, std::milli>(
                  std::chrono::steady_clock::now() - t0).count();
        compositor.Shutdown();
        return ok;
    };

    // Restores XER_VE_THREADS on every exit path (checks run in one
    // process — a leaked "1" would silently serialize every later
    // render check).
    const char* prev_env = std::getenv("XER_VE_THREADS");
    struct EnvGuard {
        ~EnvGuard() {
#if defined(_WIN32)
            // _putenv_s with an empty value deletes the variable.
            _putenv_s("XER_VE_THREADS", value.c_str());
#else
            if (value.empty()) unsetenv("XER_VE_THREADS");
            else setenv("XER_VE_THREADS", value.c_str(), 1);
#endif
        }
        std::string value;
    } guard{prev_env != nullptr ? prev_env : ""};
    const auto set_threads = [](const char* v) {
#if defined(_WIN32)
        _putenv_s("XER_VE_THREADS", v);
#else
        setenv("XER_VE_THREADS", v, 1);
#endif
    };

    std::vector<std::uint8_t> serial, pooled;
    double serial_ms = 0, pooled_ms = 0;
    set_threads("1");
    if (!render(&serial, &serial_ms, &err)) {
        return "serial render failed: " + err;
    }
    // Overshoot clamps to the pool's hardware bound (parallel_rows.cc).
    set_threads("64");
    if (!render(&pooled, &pooled_ms, &err)) {
        return "pooled render failed: " + err;
    }
    if (serial.size() != pooled.size() ||
        std::memcmp(serial.data(), pooled.data(), serial.size()) != 0) {
        return "parallel rows changed pixels: serial/pooled outputs "
               "differ";
    }
    std::fprintf(stderr,
                 "  parallel_determinism: serial %.1f ms  pooled "
                 "%.1f ms  bytes %zu identical\n",
                 serial_ms, pooled_ms, serial.size());
    return {};
}

// ---- l2_frame_cache ---------------------------------------------------
// Disk tier behind the RAM EffectFrameCache. Hermetic: the explicit
// ctor (no env gate) rooted under SmokeTempDir, a RAM capacity of
// exactly one frame, then store A -> store B (A evicts from RAM, both
// write-through to disk) -> Flush -> Lookup(A) must be an L2 hit that
// promotes the decoded .dxcfz bytes back into RAM, pixel-exact. Then
// a second Lookup(A) is a RAM hit (promotion works), and stats assert
// the counters moved the right way.
std::string CheckL2FrameCache() {
    const auto dir = SmokeTempDir() / "l2_frame_cache";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    constexpr int kW = 64, kH = 36;
    const std::size_t frame_bytes =
        static_cast<std::size_t>(kW) * kH * 4;
    auto l2 = std::make_shared<L2FrameCache>(
        dir, /*capacity_bytes*/ 64ull * 1024ull * 1024ull);
    EffectFrameCache cache(frame_bytes);   // exactly one frame fits
    cache.SetDiskTier(l2);

    const auto make_frame = [](std::uint8_t seed) {
        std::vector<std::uint8_t> px(kW * kH * 4);
        for (std::size_t i = 0; i < px.size(); ++i) {
            px[i] = static_cast<std::uint8_t>(seed + i * 31u);
        }
        video::Frame f;
        f.Adopt(kW, kH, video::PixelFormat::BGRA8, std::move(px));
        return f;
    };
    EffectFrameCache::Key ka{"clip-a", 1000, 1111};
    EffectFrameCache::Key kb{"clip-b", 2000, 2222};
    const video::Frame fa = make_frame(7), fb = make_frame(101);
    cache.Store(ka, fa);
    cache.Store(kb, fb);      // RAM capacity: 1 frame -> ka evicts
    l2->Flush();              // async writer drains to .dxcfz

    auto stats = cache.GetStats();
    if (stats.entries != 1 || stats.evictions != 1) {
        return "RAM tier did not evict as expected";
    }
    const auto l2st0 = l2->GetStats();
    if (l2st0.stores != 2) {
        return "write-through did not store 2 frames to disk";
    }

    video::Frame out;
    if (!cache.Lookup(ka, &out)) {
        return "L2 lookup miss for evicted frame";
    }
    if (out.Width() != kW || out.Height() != kH ||
        out.DataSize() != fa.DataSize() ||
        std::memcmp(out.Data(), fa.Data(), fa.DataSize()) != 0) {
        return "L2-promoted frame pixels differ";
    }
    stats = cache.GetStats();
    if (stats.l2_hits != 1 || stats.hits != 1) {
        return "L2 hit not counted in cache stats";
    }
    // The promote wrote ka back into RAM — a second lookup must be a
    // pure RAM hit (l2_hits stays 1) and must have evicted kb again.
    if (!cache.Lookup(ka, &out)) {
        return "promoted frame not served from RAM";
    }
    stats = cache.GetStats();
    if (stats.hits != 2 || stats.l2_hits != 1) {
        return "RAM re-hit after promote not counted";
    }
    // kb is still on disk even though it fell out of RAM again.
    if (!cache.Lookup(kb, &out) ||
        out.DataSize() != fb.DataSize() ||
        std::memcmp(out.Data(), fb.Data(), fb.DataSize()) != 0) {
        return "second frame did not survive RAM eviction via L2";
    }
    const auto l2st = l2->GetStats();
    std::fprintf(stderr,
                 "  l2_frame_cache: stores %llu hits %llu misses %llu "
                 "bytes_on_disk %llu\n",
                 (unsigned long long)l2st.stores,
                 (unsigned long long)l2st.hits,
                 (unsigned long long)l2st.misses,
                 (unsigned long long)l2st.bytes_on_disk);
    return {};
}

// ---- preview_perf ---------------------------------------------------
// End-to-end monitor-preview throughput harness — the check that
// answers "время рендера кадров". A deterministic fake decoder at the
// canvas size isolates the PIPELINE cost (decode ~0 ms) so the
// reported per-stage table splits render vs deliver honestly, and a
// manual FrameClock makes every tick land on a fresh frame — the
// measured number is pure render+deliver throughput, not wall-clock
// luck. Bound: a basic 640x360 timeline must present faster than
// realtime (>30 fps of engine work per frame).

// Deterministic decoder: endless WxH frames at a fixed fps. Each
// NextFrame writes a cheap moving gradient so the warp path sees
// realistic (non-uniform) pixels; decode time is counted so the
// report can separate "decode" from "composite" inside render_ms.
class PerfDecoder final : public IMediaDecoder {
public:
    PerfDecoder(int w, int h, double fps)
        : w_(w), h_(h), fps_(fps) {}
    bool Open(const std::string& utf8_path,
              std::string* /*error_out*/) override {
        opened_path_ = utf8_path;
        pos_ = 0.0;
        return true;
    }
    void Close() override {}
    bool IsOpen() const override { return !opened_path_.empty(); }
    bool NextFrame(std::vector<std::uint8_t>* bgra, int* width,
                   int* height) override {
        const auto d0 = std::chrono::steady_clock::now();
        bgra->resize(static_cast<std::size_t>(w_) * h_ * 4u);
        // Moving 16px block pattern — compressible in cost terms but
        // not uniform, so resample/blend loops can't early-out.
        const int shift = static_cast<int>(pos_ * fps_) & 15;
        std::uint8_t* px = bgra->data();
        for (int y = 0; y < h_; ++y) {
            std::uint8_t* row = px + static_cast<std::size_t>(y) * w_ * 4u;
            for (int x = 0; x < w_; ++x) {
                const bool on = (((x + shift) >> 4) + (y >> 4)) & 1;
                row[x * 4 + 0] = on ? 200 : 30;
                row[x * 4 + 1] = on ? 160 : 30;
                row[x * 4 + 2] = on ? 90 : 30;
                row[x * 4 + 3] = 255;
            }
        }
        *width = w_;
        *height = h_;
        pos_ += 1.0 / fps_;
        decode_ns_.fetch_add(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - d0)
                .count()));
        decode_calls_.fetch_add(1);
        return true;
    }
    bool Seek(double seconds) override {
        pos_ = std::max(0.0, seconds);
        return true;
    }
    double GetPositionSeconds() const override { return pos_; }
    double GetFps() const override { return fps_; }
    double GetDurationSeconds() const override { return 60.0; }
    int GetWidth() const override { return w_; }
    int GetHeight() const override { return h_; }
    void EnableAudioTap(bool) override {}
    bool HasAudio() const override { return false; }
    double GetAudioStartSeconds() const override { return 0.0; }
    double GetAudioTimeBase() const override { return 0.0; }
    bool ReadAudioFrames(
        std::vector<XER::Bridge::FFmpeg::AudioFrameInfo>* /*out*/,
        int /*max_frames*/) override {
        return false;
    }
    bool AudioDrained() const override { return true; }
    std::uint64_t GetAudioEpoch() const override { return 0; }

    // Aggregate across every instance the factories hand out (the
    // compositor opens one per clip session).
    static std::atomic<std::uint64_t> decode_calls_;
    static std::atomic<std::uint64_t> decode_ns_;

private:
    int w_;
    int h_;
    double fps_;
    std::string opened_path_;
    double pos_ = 0.0;
};
std::atomic<std::uint64_t> PerfDecoder::decode_calls_{0};
std::atomic<std::uint64_t> PerfDecoder::decode_ns_{0};

// Virtual-time clock for the engine: NowSeconds only advances through
// SleepSeconds, so each playing tick lands exactly one project frame
// ahead regardless of how long the render actually took.
class PerfManualClock final : public FrameClock {
public:
    double NowSeconds() const override { return now_; }
    void SleepSeconds(double seconds) override {
        if (seconds > 0.0) {
            now_ += seconds;
        }
        // Let the harness thread observe progress without burning the
        // CPU the engine worker needs for the measurement.
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }

private:
    double now_ = 0.0;
};

std::string CheckPreviewPerf() {
    constexpr int kW = 640;
    constexpr int kH = 360;
    constexpr int kFps = 30;
    constexpr int kWarmupFrames = 15;
    constexpr int kMeasureFrames = 60;
    Project p;
    p.width = kW;
    p.height = kH;
    p.fps_num = kFps;
    p.fps_den = 1;
    p.tracks.push_back(Track{TrackKind::Video, "V1"});
    p.tracks.push_back(Track{TrackKind::Audio, "A1"});
    Clip clip;
    clip.id = "perf.mp4";
    clip.track = 0;
    clip.timeline_start = 0.0;
    clip.duration = 30.0;
    clip.source.kind = SourceKind::Media;
    clip.source_path = "perf_synthetic.mp4";   // PerfDecoder ignores it
    p.clips.push_back(clip);

    auto factory = MediaDecoderFactory{[] {
        return MediaDecoderPtr(new PerfDecoder(kW, kH, kFps));
    }};

    // ---- stage A: engine end-to-end at full quality ----------------
    PreviewEngine::PerfStats full_stats;
    std::uint64_t presented = 0;
    {
        struct CountSink : PreviewEngine::Sink {
            void OnVideoFrame(
                Render::scoped_refptr<Render::VideoFrame> f) override {
                ++frames;
                last_w = f->visible_rect().width;
                last_h = f->visible_rect().height;
            }
            void OnAudioPeakLevels(float, float) override {}
            void OnPlayhead(double) override {}
            std::atomic<int> frames{0};
            std::atomic<int> last_w{0};
            std::atomic<int> last_h{0};
        } sink;
        PreviewEngine engine;
        PreviewOptions po;
        po.decoder_factory = factory;
        po.clock = std::make_shared<PerfManualClock>();
        po.audio_enabled = false;
        std::string err;
        if (!engine.Init(p, po, &sink, &err)) {
            return "perf engine init failed: " + err;
        }
        engine.SetPlaying(true);
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (sink.frames.load() < kWarmupFrames + kMeasureFrames &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (sink.frames.load() < kWarmupFrames + kMeasureFrames) {
            return "perf playback stalled at " +
                   std::to_string(sink.frames.load()) + " frames";
        }
        // fx-free timeline: the autocache gate must leave the worker
        // off — no pre-render thread competing for the measured core.
        // WaitAutoCacheIdle returns trivially-true when disabled, so
        // this also flushes any settle delay if the gate regressed.
        engine.WaitAutoCacheIdle(10000);
        const AutoCacher::Stats ac = engine.AutoCacheStats();
        if (ac.done != 0 || ac.queued != 0) {
            return "autocache ran on an fx-free timeline (done=" +
                   std::to_string(ac.done) + ")";
        }
        engine.ResetPerfStats();
        const int warm_target = sink.frames.load() + kMeasureFrames;
        while (sink.frames.load() < warm_target &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        full_stats = engine.GetPerfStats();
        presented = static_cast<std::uint64_t>(sink.frames.load());
        if (sink.last_w.load() != kW || sink.last_h.load() != kH) {
            return "full-quality frame dims drifted";
        }

        // ---- stage B: quality tier 0.5 — canvas scaling --------------
        engine.ResetPerfStats();
        engine.SetQuality(0.5f);
        const int half_target = sink.frames.load() + kMeasureFrames;
        while (sink.frames.load() < half_target &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const PreviewEngine::PerfStats half_stats =
            engine.GetPerfStats();
        const int exp_w = (kW + 1) / 2;
        const int exp_h = kH / 2;
        if (sink.last_w.load() != exp_w || sink.last_h.load() != exp_h) {
            return "half-quality frame dims wrong: got " +
                   std::to_string(sink.last_w.load()) + "x" +
                   std::to_string(sink.last_h.load()) + " want " +
                   std::to_string(exp_w) + "x" + std::to_string(exp_h);
        }
        engine.Shutdown();

        const auto avg = [](double ms, std::uint64_t n) {
            return n == 0 ? 0.0 : ms / static_cast<double>(n);
        };
        const double decode_ms =
            static_cast<double>(PerfDecoder::decode_ns_.load()) / 1e6;
        const std::uint64_t decode_n = PerfDecoder::decode_calls_.load();
        const double full_frame = avg(
            full_stats.render_ms + full_stats.deliver_ms,
            full_stats.renders);
        const double half_frame = avg(
            half_stats.render_ms + half_stats.deliver_ms,
            half_stats.renders);
        std::fprintf(
            stderr,
            "  preview_perf: %llux%llu@%dfps media clip, %llu frames\n"
            "    full q: render %.2f ms (decode %.2f ms inside) "
            "deliver %.2f ms audio %.2f ms -> %.1f fps\n"
            "    half q: render %.2f ms deliver %.2f ms -> %.1f fps "
            "(%.0f%% of full-res cost)\n",
            (unsigned long long)kW, (unsigned long long)kH, kFps,
            (unsigned long long)presented,
            avg(full_stats.render_ms, full_stats.renders),
            avg(decode_ms, decode_n),
            avg(full_stats.deliver_ms, full_stats.renders),
            avg(full_stats.audio_ms, full_stats.ticks),
            full_frame > 0.0 ? 1000.0 / full_frame : 0.0,
            avg(half_stats.render_ms, half_stats.renders),
            avg(half_stats.deliver_ms, half_stats.renders),
            half_frame > 0.0 ? 1000.0 / half_frame : 0.0,
            full_frame > 0.0 ? 100.0 * half_frame / full_frame : 0.0);
        // The bound: >30fps of render+deliver on a basic timeline.
        // (Half-quality is a report only — no bound, it must simply
        // be faster and correctly sized.)
        if (full_frame >= 1000.0 / 30.0) {
            return "basic 640x360 timeline below realtime: " +
                   std::to_string(full_frame) + " ms/frame";
        }
        if (half_stats.renders == 0) {
            return "half-quality tier produced no frames";
        }
    }
    return {};
}

#include "smoke/effects_audio.inc"
#include "smoke/projects_media.inc"
#include "smoke/extensions.inc"
#include "smoke/ai_render.inc"
#include "smoke/photo.inc"

using CheckFn = std::string (*)();
struct CheckEntry {
    const char* name;
    CheckFn fn;
    const char* group = "@core";
};

// Order is part of the contract --smoke-list advertises. Cheap pure
// checks first; the heavyweight boot and FFmpeg export go last.

// Non-ASCII path round-trip across every layer media files cross:
// UTF-8 helper conversions, raw stream I/O, directory enumeration,
// atomic publish rename, and the FFmpeg-backed audio save/load chain.
// Filenames mix Cyrillic, spaces, CJK and a non-BMP emoji — hex escapes
// keep this independent of the compiler's source charset.
std::string CheckUtf8Paths() {
    namespace HPath = XER::Helper::Path;
    std::error_code ec;
    const auto dir = SmokeTempDir() / "utf8_paths";
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    if (!std::filesystem::is_directory(dir, ec)) {
        return "cannot create the utf8 smoke dir";
    }

    // "тест файл 音🎬" — Cyrillic words, a space, CJK, non-BMP emoji.
    const std::string leaf =
        "\xD1\x82\xD0\xB5\xD1\x81\xD1\x82 \xD1\x84\xD0\xB0\xD0\xB9\xD0\xBB"
        " \xE9\x9F\xB3\xF0\x9F\x8E\xAC";
    if (!std::filesystem::is_directory(
            HPath::FromUtf8(HPath::ToUtf8(dir)), ec)) {
        return "UTF-8 dir round-trip broke the path";
    }

    // 1. Stream I/O through the conversion layer.
    const std::string utf8_file =
        HPath::ToUtf8(dir) + "/" + leaf + ".bin";
    const std::string payload = std::string("xer-utf8:") +
        "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";  // "привет"
    {
        std::ofstream out(HPath::FromUtf8(utf8_file),
                          std::ios::binary | std::ios::trunc);
        if (!out) return "ofstream cannot create a Cyrillic file";
        out << payload;
    }
    if (!std::filesystem::is_regular_file(HPath::FromUtf8(utf8_file),
                                          ec)) {
        return "Cyrillic file missing right after creation";
    }
    {
        std::ifstream in(HPath::FromUtf8(utf8_file), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        if (ss.str() != payload) {
            return "Cyrillic file content round-trip mismatch";
        }
    }

    // 2. Directory enumeration must surface the same UTF-8 name.
    bool enumerated = false;
    for (const auto& entry :
         std::filesystem::directory_iterator(dir, ec)) {
        if (HPath::ToUtf8(entry.path().filename()) == leaf + ".bin") {
            enumerated = true;
        }
    }
    if (!enumerated) {
        return "directory_iterator mangles the Cyrillic filename";
    }

    // 3. Atomic publish rename between two non-ASCII names.
    const std::string renamed =
        HPath::ToUtf8(dir) + "/" + leaf + " \xD0\xB3\xD0\xBE\xD1\x82\xD0\xBE\xD0\xB2\xD0\xBE.bin";
    if (!HPath::AtomicReplace(HPath::FromUtf8(utf8_file),
                              HPath::FromUtf8(renamed))) {
        return "AtomicReplace failed across Cyrillic names";
    }
    if (!std::filesystem::is_regular_file(HPath::FromUtf8(renamed), ec) ||
        std::filesystem::is_regular_file(HPath::FromUtf8(utf8_file), ec)) {
        return "AtomicReplace left the wrong file set behind";
    }

    // 4. NormalizeUtf8Path keeps valid UTF-8 byte-identical.
    if (HPath::NormalizeUtf8Path(renamed) != renamed) {
        return "NormalizeUtf8Path mangled valid UTF-8";
    }

    // 5. End-to-end media chain: encode PCM to a Cyrillic-named WAV
    // through the FFmpeg bridge, decode it back, compare the audio.
    using AudioEdit::Pcm;
    Pcm pcm;
    pcm.sample_rate = 48000;
    pcm.ch.assign(1, std::vector<float>(48000 / 4, 0.0f));  // 0.25 s
    for (std::size_t i = 0; i < pcm.ch[0].size(); ++i) {
        pcm.ch[0][i] =
            0.5f * std::sin(2.0 * 3.14159265358979323846 * 440.0 *
                            static_cast<double>(i) / 48000.0);
    }
    const std::string wav_utf8 = HPath::ToUtf8(dir) + "/" + leaf + ".wav";
    const AudioEdit::AudioFormat* fmt = AudioEdit::FormatForPath(wav_utf8);
    if (fmt == nullptr) return "no WAV format registered for export";
    std::string error;
    if (!AudioEdit::SaveAudio(pcm, wav_utf8, *fmt, 0, &error)) {
        return "SaveAudio to a Cyrillic path failed: " + error;
    }
    if (!std::filesystem::is_regular_file(HPath::FromUtf8(wav_utf8), ec)) {
        return "the Cyrillic WAV never landed on disk";
    }
    Pcm back;
    if (!AudioEdit::LoadAudio(wav_utf8, &back, nullptr, &error)) {
        return "LoadAudio from a Cyrillic path failed: " + error;
    }
    if (back.sample_rate != 48000 || back.Channels() != 1) {
        return "WAV round-trip changed rate/channels";
    }
    const std::int64_t drift =
        back.Frames() > pcm.Frames() ? back.Frames() - pcm.Frames()
                                     : pcm.Frames() - back.Frames();
    if (drift > 64) {
        return "WAV round-trip lost audio frames";
    }
    if (!back.ch.empty() && back.ch[0].size() > 4800) {
        float peak = 0.0f;
        for (std::size_t i = 0; i < 4800; ++i) {
            peak = std::max(peak, std::fabs(back.ch[0][i]));
        }
        if (peak < 0.3f) {
            return "WAV round-trip came back silent";
        }
    }
    return {};
}

constexpr CheckEntry kChecks[] = {
    {"utf8_paths", &CheckUtf8Paths},
    {"timecode", &CheckTimecode},
    {"sequence_presets", &CheckSequencePresets},
    {"timeline_model", &CheckTimelineModel},
    {"timeline_history", &CheckTimelineHistory},
    {"source_edit", &CheckSourceEdit},
    {"transcript_editing", &CheckTranscriptEditing},
    {"captions", &CheckCaptions},
    {"transcribe_cap", &CheckTranscribeCap},
    {"keyboard_map", &CheckKeyboardMap},
    {"export_presets", &CheckExportPresets},
    {"generated_source", &CheckGeneratedSource},
    {"text_style_ext", &CheckTextStyleExt},
    {"compositor_render", &CheckCompositorRender},
    {"blend_modes", &CheckBlendModes},
    {"screenshot_png", &CheckScreenshotPng},
    {"ui_screenshot_diff", &CheckUiScreenshotDiff},
    {"curves_lens", &CheckCurvesAndLens},
    {"preview_quality", &CheckPreviewQualityScale},
    {"fx_frame_cache", &CheckFxFrameCache},
    {"auto_cache", &CheckAutoCache},
    {"parallel_determinism", &CheckParallelDeterminism},
    {"l2_frame_cache", &CheckL2FrameCache},
    {"preview_perf", &CheckPreviewPerf},
    {"js_fx", &CheckJsFx, "@effects_audio"},
    {"builtin_fx", &CheckBuiltinFx, "@effects_audio"},
    {"xfade", &CheckXfade, "@effects_audio"},
    {"xer_transitions", &CheckXerTransitions, "@effects_audio"},
    {"audio_fx_rack", &CheckAudioFxRack, "@effects_audio"},
    {"film_fx", &CheckFilmFx, "@effects_audio"},
    {"audio_mixer", &CheckAudioMixer, "@effects_audio"},
    {"audio_sync", &CheckAudioSync, "@effects_audio"},
    {"project_store", &CheckProjectStore, "@projects_media"},
    {"generated_layers", &CheckGeneratedLayers, "@projects_media"},
    {"project_autosave", &CheckProjectAutosave, "@projects_media"},
    {"media_catalog", &CheckMediaCatalog, "@projects_media"},
    {"proxy_workflow", &CheckProxyWorkflow, "@projects_media"},
    {"records_store", &CheckRecordsStore, "@projects_media"},
    {"project_manager", &CheckProjectManager, "@projects_media"},
    {"media_import_filter", &CheckMediaImportFilter, "@projects_media"},
    {"lut_manager", &CheckLutManager, "@projects_media"},
    {"url_import", &CheckUrlImport, "@projects_media"},
    {"probe_classification", &CheckProbeClassification, "@projects_media"},
    {"poster_cache_lru", &CheckPosterCacheLru, "@projects_media"},
    {"media_worker", &CheckMediaWorker, "@projects_media"},
    {"sync_worker", &CheckSyncMediaWorker, "@projects_media"},
    {"fx_worker", &CheckFxScriptWorker, "@projects_media"},
    {"ext_runtime", &CheckExtRuntime, "@extensions"},
    {"ext_bridge", &CheckExtBridge, "@extensions"},
    {"ext_xejslib", &CheckExtXejslib, "@extensions"},
    {"ve_core_v3", &CheckVeCoreV3, "@extensions"},
    {"assets_icons", &CheckAssetsIcons, "@projects_media"},
    {"extensions_panel", &CheckExtensionsPanelData, "@projects_media"},
    {"ext_xsjo", &CheckExtXsjo, "@projects_media"},
    {"nn_backends", &CheckNnBackends, "@ai_render"},
    {"ai_find_object", &CheckAiFindObject, "@ai_render"},
    {"ai_tags", &CheckAiTags, "@ai_render"},
    {"smart_reframe", &CheckSmartReframe, "@ai_render"},
    {"object_track", &CheckObjectTrack, "@ai_render"},
    {"silero_vad", &CheckSileroVad, "@ai_render"},
    {"face_detect", &CheckFaceDetect, "@ai_render"},
    {"upscale_x4v3", &CheckUpscaleX4v3, "@ai_render"},
    {"rife_interp", &CheckRifeInterp, "@ai_render"},
    {"sam2_track", &CheckSam2Track, "@ai_render"},
    // Env-gated: ai_lab_ops crashes inside ORT SAM inference on this machine
    // (onnxruntime + SAM encoder/decoder; fails before any repo code returns,
    // confirmed 2026-11-23). Re-enable when the ORT/model stack is fixed.
    // {"ai_lab_ops", &CheckAiLabOps, "@ai_render"},
    {"cuda_decode", &CheckCudaDecode, "@ai_render"},
    {"cuda_encode", &CheckCudaEncode, "@ai_render"},
    {"frame_render", &CheckFrameRender, "@ai_render"},
    {"photo_m1", &CheckPhotoM1, "@photo"},
    {"photo_m2", &CheckPhotoM2, "@photo"},
    {"photo_m4", &CheckPhotoM4, "@photo"},
    {"app_boot", &CheckAppBoot},
    {"export_render", &CheckExportRender, "@projects_media"},
};

// Registered checks beyond the compiled-in list — exe-side additions
// (e.g. PhotoWorkspace, which lives in the video_editor target, not
// the UI-free core this file compiles into).
std::deque<std::string>& ExtraCheckNames() {
    static std::deque<std::string> names;
    return names;
}
std::vector<CheckEntry>& ExtraChecks() {
    static std::vector<CheckEntry> extra;
    return extra;
}

std::vector<CheckEntry> AllChecks() {
    std::vector<CheckEntry> all(std::begin(kChecks), std::end(kChecks));
    const auto& extra = ExtraChecks();
    all.insert(all.end(), extra.begin(), extra.end());
    return all;
}

}  // namespace

void RegisterCheck(std::string name, CheckFn fn) {
    if (fn == nullptr) return;
    // deque storage keeps the c_str() stable for the entry's lifetime.
    ExtraCheckNames().push_back(std::move(name));
    CheckEntry entry;
    entry.group = "@ui";
    entry.name = ExtraCheckNames().back().c_str();
    entry.fn = fn;
    ExtraChecks().push_back(entry);
}

std::vector<std::string> CheckNames() {
    std::vector<std::string> names;
    const auto all = AllChecks();
    names.reserve(all.size());
    for (const CheckEntry& entry : all) {
        names.emplace_back(entry.name);
    }
    return names;
}

int RunAll(const std::string& prefix) {
    // Keep libav chatter off stderr — encoder stats are noise here;
    // real encode failures still surface through the check's reason.
    FFmpeg::SetLogLevel(FFmpeg::LogLevel::kError);

    // Hard cap: a hung check (deadlocked decoder, stuck V8 isolate)
    // still takes the process down non-zero instead of blocking a
    // harness forever. Cancellable: once the suite reports its result
    // the flag is armed so a slow CRT/FFmpeg teardown past the
    // deadline can no longer fire a spurious _Exit after
    // "SMOKE RESULT OK". Detached — normal exit kills it first.
    auto watchdog_done = std::make_shared<std::atomic<bool>>(false);
    std::thread([watchdog_done] {
        const auto deadline =
            std::chrono::steady_clock::now() +
            std::chrono::seconds(kWatchdogSeconds);
        while (std::chrono::steady_clock::now() < deadline &&
               !watchdog_done->load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(50));
        }
        if (watchdog_done->load(std::memory_order_acquire)) {
            return;
        }
        std::fprintf(stdout,
                     "SMOKE watchdog FAIL exceeded %d seconds\n",
                     kWatchdogSeconds);
        std::fflush(stdout);
        std::_Exit(1);
    }).detach();

    int failures = 0;
    int selected = 0;
    for (const CheckEntry& entry : AllChecks()) {
        if (prefix.starts_with('@')) {
            if (prefix != entry.group) continue;
        } else if (!std::string_view(entry.name).starts_with(prefix)) {
            continue;
        }
        ++selected;
        const auto started = std::chrono::steady_clock::now();
        const std::string reason = entry.fn();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started)
                .count();
        if (reason.empty()) {
            std::fprintf(stdout, "SMOKE %s OK\n", entry.name);
        } else {
            ++failures;
            std::fprintf(stdout, "SMOKE %s FAIL %s\n", entry.name,
                         reason.c_str());
        }
        std::fprintf(stderr, "  (%lld ms)\n",
                     static_cast<long long>(elapsed));
        std::fflush(stdout);
    }
    if (!selected) ++failures;
    std::fprintf(stdout, "SMOKE RESULT %s\n",
                 failures == 0 ? "OK" : "FAIL");
    std::fflush(stdout);
    // Disarm the watchdog before teardown — the result line is out.
    watchdog_done->store(true, std::memory_order_release);
    return failures == 0 ? 0 : 1;
}

}  // namespace Smoke
}  // namespace XER::VideoEditor
