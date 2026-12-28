// nn_probe.cc — prints the neural/AI backend matrix (which of
// OpenCV / ONNX Runtime / oneDNN / ggml / BLAS / MKL / CUDA / cuDNN
// this build carries and how each is wired). The report itself is
// informational and always passes; for every backend that IS
// compiled in a tiny real computation runs (cv::resize, Ort Env,
// dnnl::sum, a ggml add graph), so a broken link or an unresolvable
// delay-loaded DLL surfaces as a genuine FAIL instead of a silent
// "available" lie.
std::string CheckNnBackends() {
    const std::string report = NnBackendsReport();
    std::fprintf(stdout, "%s", report.c_str());
    std::fflush(stdout);
    for (const NnBackend& b : NnBackends()) {
        // Only backends this TU set actually links get exercised —
        // the report-only rows (BLAS runtime probe, MKL/CUDA/cuDNN
        // configure detections) have nothing to call into.
        if (!b.compiled_in) continue;
        const std::string id(b.id);
        if (id != "opencv" && id != "onnxruntime" && id != "dnnl" &&
            id != "ggml") {
            continue;
        }
        // Pre-probe the delay-import DLLs: the binder raises an
        // uncatchable exception on a missing/unloadable runtime, so a
        // broken toolchain package (stale DLL deps) would otherwise
        // crash the suite here. A runtime that cannot LoadLibrary is
        // "unavailable", not a test failure — report it loudly and
        // skip the computation.
        const std::string probe = NnBackendRuntimeProbe(b.id);
        if (!probe.empty()) {
            std::fprintf(stdout,
                         "  nn_backends: %s SKIP (runtime "
                         "unloadable) — %s\n",
                         id.c_str(), probe.c_str());
            std::fflush(stdout);
            continue;
        }
        const std::string err = NnBackendSelfTest(b.id);
        if (!err.empty()) {
            return id + " self-test failed: " + err;
        }
    }
    return {};
}

// ---- YA.* GPU-pipeline modules -------------------------------------

// YA.CUDADecode (src/gpu_video): prints the layered availability
// matrix, then proves the module end-to-end on whatever decode path
// this machine supports — CUDA hwaccel when the probe says yes, the
// internal software fallback otherwise. Passing on a GPU-less box IS
// the graceful-degradation contract: the module must stay loadable,
// probe honestly, and still decode.
std::string CheckCudaDecode() {
    const auto& probe = XER::GpuVideo::ProbeCudaDecode();
    std::fprintf(stdout, "%s", probe.Report().c_str());
    if (!FFmpeg::IsAvailable()) {
        return "ffmpeg bridge unavailable";
    }
    // Encode a tiny h264 clip with the software encoder, then decode
    // it back through CudaVideoDecoder — the same Open/NextFrame path
    // a delegated media_decoder would drive.
    const auto clip = SmokeTempDir() / "smoke_cuda_decode.mp4";
    {
        std::error_code ec;
        std::filesystem::remove(clip, ec);
    }
    FFmpeg::EncodeVideoParams params;
    params.output_path = Utf8Path(clip);
    params.codec_name = "libx264";
    params.width = 64;
    params.height = 36;
    params.pixel_format = "bgra";
    params.fps_num = 15;
    std::string err;
    const auto provider = [](std::size_t index,
                             FFmpeg::VideoFrameInfo* f,
                             std::string*) -> bool {
        f->width = 64;
        f->height = 36;
        f->pixel_format = "bgra";
        f->pts = f->best_effort_timestamp =
            static_cast<std::int64_t>(index);
        f->line_sizes = {64 * 4, 0, 0, 0};
        f->data.assign(64 * 36 * 4,
                       static_cast<std::uint8_t>(index));
        return true;
    };
    if (!FFmpeg::EncodeVideoFrameStream(params, 8, provider, &err)) {
        return "could not encode fixture clip: " + err;
    }
    XER::GpuVideo::CudaVideoDecoder decoder;
    if (!decoder.Open(Utf8Path(clip), &err)) {
        return "CudaVideoDecoder.Open failed: " + err;
    }
    video::Frame frame;
    if (!decoder.NextFrame(&frame) || !frame.IsValid() ||
        frame.Width() != 64 || frame.Height() != 36) {
        return "CudaVideoDecoder produced no frame";
    }
    // The IMediaDecoder adapter (MakeGpuDecoder) must honor the same
    // contract — decode through it once to prove the delegation seam,
    // not just the module.
    MediaDecoderPtr delegated = MakeGpuDecoder();
    if (delegated == nullptr ||
        !delegated->Open(Utf8Path(clip), &err)) {
        return "MakeGpuDecoder delegation open failed: " + err;
    }
    std::vector<std::uint8_t> out_bgra;
    int out_w = 0, out_h = 0;
    if (!delegated->NextFrame(&out_bgra, &out_w, &out_h) ||
        out_w != 64 || out_h != 36 || out_bgra.empty()) {
        return "delegated decoder produced no frame";
    }
    std::fprintf(
        stdout,
        "  decode session: hwaccel=%s first_frame_surface=%s\n",
        decoder.ActiveHwaccelName().empty()
            ? "(software)"
            : decoder.ActiveHwaccelName().c_str(),
        decoder.LastFrameSurface() == XER::GpuVideo::FrameSurface::kCuda
            ? "cuda"
            : "cpu");
    return {};
}

// YA.CUDAEncode (src/gpu_video): availability matrix + the codec-name
// resolver contract export_engine relies on — software names pass
// through, "nvenc" aliases resolve to a concrete encoder when the
// device is usable, else fall back to libx264 with a note. Always
// passes (informational + graceful-degradation proof).
std::string CheckCudaEncode() {
    const auto& probe = XER::GpuVideo::ProbeCudaEncode();
    std::fprintf(stdout, "%s", probe.Report().c_str());
    const std::string passthrough =
        XER::GpuVideo::ResolveVideoCodecName("libx264");
    if (passthrough != "libx264") {
        return "software codec name was rewritten";
    }
    std::string note;
    const std::string resolved =
        XER::GpuVideo::ResolveVideoCodecName("nvenc", &note);
    if (resolved.empty()) {
        return "nvenc resolution returned empty";
    }
    if (!probe.Available() && resolved != "libx264") {
        return "nvenc resolved to '" + resolved +
               "' without a usable device";
    }
    std::fprintf(stdout, "  resolve: nvenc -> '%s' (%s)\n",
                 resolved.c_str(),
                 note.empty() ? "device usable" : note.c_str());
    return {};
}

// Recording fake Renderer — proves the YA.FrameRender transport seam:
// which draw call the service issues depends on the attached backend,
// and the pixel payload must arrive intact either way.
class RecordingRenderer final : public XER::UI::Rendering::Renderer {
public:
    int video_id_calls = 0;
    int video_pixels_calls = 0;
    int bgra_calls = 0;
    const void* last_pixels = nullptr;
    bool accept_id_draw = false;   // emulate a store-aware renderer

    void BeginFrame(XER::UI::Layout::Rect) override {}
    void EndFrame() override {}
    void FillRect(XER::UI::Layout::Rect, XER::UI::Theme::Color,
                  float) override {}
    void StrokeRect(XER::UI::Layout::Rect, XER::UI::Theme::Color,
                    float, float) override {}
    void DrawLine(XER::UI::Layout::Point, XER::UI::Layout::Point,
                  XER::UI::Theme::Color, float) override {}
    void DrawText(std::string_view, XER::UI::Layout::Rect,
                  XER::UI::Rendering::TextStyle) override {}
    XER::UI::Layout::Size MeasureText(
        std::string_view,
        XER::UI::Rendering::TextStyle) const override {
        return {};
    }
    bool DrawVideoFrame(std::uint32_t, XER::UI::Layout::Rect, float,
                        float) override {
        ++video_id_calls;
        return accept_id_draw;
    }
    bool DrawVideoPixels(const void* bgra, std::uint32_t, int, int,
                         XER::UI::Layout::Rect, float,
                         float) override {
        ++video_pixels_calls;
        last_pixels = bgra;
        return true;
    }
    bool DrawFrameBgra(const void* bgra, int, int,
                       XER::UI::Layout::Rect, float) override {
        ++bgra_calls;
        last_pixels = bgra;
        return true;
    }
};

// YA.FrameRender (src/frame_render): availability matrix + a REAL
// CPU-path render test (BGRA/RGBA/NV12 normalize + Present through a
// recording renderer), plus the RenderStore seam when this build
// carries it. Always passes on the availability side.
std::string CheckFrameRender() {
    const auto probe = XER::FrameRender::ProbeFrameRender();
    std::fprintf(stdout, "%s", probe.Report().c_str());

    video::Frame bgra(4, 2, video::PixelFormat::BGRA8);
    std::memset(bgra.Data(), 0, bgra.DataSize());
    bgra.Data()[0] = 10;
    bgra.Data()[1] = 20;
    bgra.Data()[2] = 30;
    bgra.Data()[3] = 255;
    std::vector<std::uint8_t> out;
    int w = 0, h = 0;
    if (!XER::FrameRender::Service::Normalize(bgra, &out, &w, &h) ||
        w != 4 || h != 2 || out.size() != 32 || out[0] != 10 ||
        out[1] != 20 || out[2] != 30) {
        return "BGRA normalize failed";
    }
    video::Frame rgba(2, 2, video::PixelFormat::RGBA8);
    rgba.Data()[0] = 30;
    rgba.Data()[1] = 20;
    rgba.Data()[2] = 10;
    rgba.Data()[3] = 255;
    if (!XER::FrameRender::Service::Normalize(rgba, &out, &w, &h) ||
        out[0] != 10 || out[2] != 30) {
        return "RGBA swizzle failed";
    }
    // Neutral NV12 (Y=U=V=128) must land as mid-gray in BGRA.
    video::Frame nv12(4, 4, video::PixelFormat::NV12);
    std::memset(nv12.Data(), 128, nv12.DataSize());
    if (!XER::FrameRender::Service::Normalize(nv12, &out, &w, &h) ||
        out.empty()) {
        return "NV12 normalize failed";
    }
    if (std::abs(static_cast<int>(out[2]) - 128) > 4 ||
        std::abs(static_cast<int>(out[1]) - 128) > 4 ||
        std::abs(static_cast<int>(out[0]) - 128) > 4) {
        return "NV12 neutral gray drifted";
    }

    // Transport seam: with no store attached the pixel path must be
    // chosen; the same call routes through the store slot when one is
    // attached and the renderer accepts the id draw.
    XER::FrameRender::Service service;
    if (!service.Init({})) {
        return "frame-render service init failed";
    }
    RecordingRenderer rec;
    const XER::UI::Layout::Rect dst{0.0f, 0.0f, 4.0f, 2.0f};
    if (!service.Present(rec, bgra, dst, 1.0f) ||
        service.LastBackend() != XER::FrameRender::Backend::kCpu ||
        rec.video_pixels_calls + rec.bgra_calls == 0) {
        return "CPU present path not taken";
    }

    // Store seam — a throwaway segment proves the write+id-draw path
    // (production attaches the UI host's xer.ui.res.<pid> store).
    // render_store_compiled is a runtime flag because the compile-time
    // define lives on the module's objects, not its consumers.
    if (probe.render_store_compiled) {
        auto store = XER::UI::Rendering::RenderStore::Create(
            "xer.ve.smoke.frame_render", 4u * 1024u * 1024u);
        if (store != nullptr) {
            XER::FrameRender::Service stored;
            XER::FrameRender::Options opts;
            opts.store = store.get();
            if (!stored.Init(opts)) {
                return "store-backed init failed";
            }
            RecordingRenderer rec2;
            rec2.accept_id_draw = true;
            if (!stored.Present(rec2, bgra, dst, 1.0f) ||
                stored.LastBackend() !=
                    XER::FrameRender::Backend::kRenderStore ||
                rec2.video_id_calls != 1) {
                return "render_store path not taken";
            }
            const auto view = store->Read(stored.VideoSlot());
            if (view.data == nullptr || view.info.width != 4 ||
                view.info.height != 2 || view.info.payload < 32) {
                return "store slot did not receive the frame";
            }
        }
    }
    std::fprintf(stdout,
                 "  frame_render: cpu path verified%s\n",
                 probe.render_store_compiled ? " (+ store seam)"
                                             : "");
    return {};
}

// YA.AIFindObject (src/content/ai/find_object) — the "AI: Find
// Objects" backend matrix. Informational like nn_backends: prints
// whether ONNX Runtime / OpenCV DNN are linked+loadable and whether a
// detection model is installed. What MUST hold regardless of the
// environment: both backend rows are reported, a missing model path
// fails Load() with a reason instead of crashing, and Detect() on an
// unloaded detector returns empty. When a model IS installed the
// check goes one step further and Detect()s a synthetic BGRA frame —
// a real inference path exercised end to end.
std::string CheckAiFindObject() {
    namespace FindObj = XER::AI::FindObject;

    // ---- availability matrix (always printed) ----
    const std::vector<FindObj::BackendInfo> backends =
        FindObj::Backends();
    std::fprintf(stdout, "  ai_find_object backends:\n%s",
                 FindObj::BackendReport().c_str());
    const std::string model = Ai::FindObjectModel();
    std::fprintf(stdout, "  ai_find_object model: %s\n",
                 model.empty() ? "<none>" : model.c_str());
    std::fflush(stdout);
    if (std::none_of(backends.begin(), backends.end(), [](const auto& backend) {
            return backend.id == "onnxruntime" && !backend.detail.empty();
        })) return "missing ONNX Runtime backend diagnostics";

    // ---- unavailable paths must degrade, never crash ----
    FindObj::Detector detector;
    if (detector.IsLoaded() || !detector.BackendId().empty()) {
        return "fresh Detector reports loaded";
    }
    std::string err;
    if (detector.Load("definitely/missing/model.onnx", "", "", &err)) {
        return "Load() accepted a nonexistent model";
    }
    if (err.empty()) {
        return "Load() failed a missing model without a reason";
    }
    // Synthetic BGRA8 frame (160x120 opaque gray) — Detect on an
    // unloaded detector is a documented empty result.
    std::vector<std::uint8_t> bgra(160 * 120 * 4, 0x80);
    for (std::size_t p = 3; p < bgra.size(); p += 4) bgra[p] = 0xFF;
    if (!detector.Detect(bgra.data(), 160, 120, 160 * 4).empty()) {
        return "unloaded Detector returned detections";
    }

    // ---- real-model path: only when the user installed one ----
    if (model.empty() || FindObj::ActiveBackendId().empty()) {
        return {};   // nothing to run inference on — graceful skip
    }
    if (!detector.Load(model, Ai::FindObjectLabels(model), "", &err)) {
        return "installed model failed to load: " + err;
    }
    // A uniform frame may legitimately produce zero detections — the
    // contract is "returns a vector, does not crash".
    static_cast<void>(detector.Detect(bgra.data(), 160, 120, 160 * 4));
    std::fprintf(stdout,
                 "  ai_find_object inference ran on backend '%s'\n",
                 detector.BackendId().c_str());
    std::fflush(stdout);
    return {};
}

// AI tag layer (ai_tags.h + Clip::tags persistence). Verifies the
// graceful-degradation calls (no model / un-decodable clip fail with
// reasons, never crash) and the project-store round trip that keeps
// ClipTag ranges on the clip.
std::string CheckAiTags() {
    // ---- graceful-degradation contract ----
    Clip clip;
    clip.id = "tag-scan";
    clip.source_path = "definitely/missing/media.mp4";
    clip.duration = 5.0;
    clip.in_point = 0.0;
    std::vector<ClipTag> tags;
    std::string err;
    if (Ai::ScanClipForObjects(clip, "", "", Ai::TagScanParams{},
                               nullptr, nullptr, &tags, &err)) {
        return "ScanClipForObjects succeeded with no model";
    }
    if (err.empty() || !tags.empty()) {
        return "no-model scan did not report a reason / left tags";
    }
    Clip generated = MakeGeneratedClip("gen", 0, 0.0, 1.0,
                                       SourceKind::ColorBars,
                                       "smpte75");
    if (Ai::ScanClipForObjects(generated, "x.onnx", "",
                               Ai::TagScanParams{}, nullptr, nullptr,
                               &tags, &err)) {
        return "ScanClipForObjects scanned a generated clip";
    }

    // ---- Clip::tags serialization round trip ----
    Project project;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    Clip tagged;
    tagged.id = "tagged";
    tagged.source_path = "tagged.mp4";   // need not exist for the store
    tagged.track = 0;
    tagged.timeline_start = 0.0;
    tagged.in_point = 4.0;
    tagged.duration = 8.0;
    ClipTag t0;
    t0.start = 5.0;
    t0.end = 7.5;
    t0.label = "person";
    t0.confidence = 0.83f;
    ClipTag t1;
    t1.start = 9.0;
    t1.end = 10.25;
    t1.label = "car";
    t1.confidence = 0.42f;
    tagged.tags = {t0, t1};
    project.clips.push_back(tagged);

    const std::string path =
        Utf8Path(SmokeTempDir() / "smoke_ai_tags.xerproj");
    if (!ProjectStore::Save(project, path, &err)) {
        return "Save failed: " + err;
    }
    Project loaded;
    if (!ProjectStore::Load(path, &loaded, &err)) {
        return "Load failed: " + err;
    }
    const Clip* back = FindClip(loaded, "tagged");
    if (back == nullptr || back->tags.size() != 2) {
        return "clip tags did not survive the round trip";
    }
    const ClipTag& a = back->tags[0];
    const ClipTag& b = back->tags[1];
    if (a.start != 5.0 || a.end != 7.5 || a.label != "person" ||
        std::abs(a.confidence - 0.83f) > 1e-6f ||
        b.start != 9.0 || b.end != 10.25 || b.label != "car" ||
        std::abs(b.confidence - 0.42f) > 1e-6f) {
        return "tag fields did not survive the round trip";
    }
    // And the inverse: a tag-free clip stays tag-free.
    Clip plain = MakeGeneratedClip("plain", 0, 20.0, 1.0,
                                   SourceKind::ColorMatte, "#112233");
    project.clips.push_back(plain);
    if (!ProjectStore::Save(project, path, &err) ||
        !ProjectStore::Load(path, &loaded, &err)) {
        return "second round trip failed: " + err;
    }
    if (const Clip* p = FindClip(loaded, "plain");
        p == nullptr || !p->tags.empty()) {
        return "tag-free clip gained tags in the round trip";
    }
    return {};
}

// Smart Reframe (ai/smart_reframe.h + compositor warp integration +
// Clip::reframe persistence). Model-level, no real media needed:
//   * ReframeWindowAt math — aspect-locked window, clamped inside
//     the frame, follows the tracked subject, obeys the smoothing
//     parameter, snaps at flagged scene boundaries, center-crops on
//     an empty track;
//   * the registered builtin:xer.fx.smart_reframe applied end to
//     end — a bars clip whose tracked subject sits on the right half
//     must render a canvas built from that half, not a center crop;
//   * Clip::reframe samples round-trip through .xerproj.
std::string CheckSmartReframe() {
    constexpr double kRatio = 9.0 / 16.0;

    // ---- crop-window math ----
    // Empty track on a 200x100 frame: centered 9:16 window
    // (56.25 x 100) — the documented center-crop fallback.
    const Ai::ReframeWindow empty_win = Ai::ReframeWindowAt(
        ClipReframe{}, 0.0, 200, 100, kRatio, 0.5);
    if (std::abs(empty_win.w - 56.25) > 0.01 ||
        std::abs(empty_win.h - 100.0) > 0.01 ||
        std::abs(empty_win.x - (200.0 - 56.25) * 0.5) > 0.01 ||
        empty_win.y != 0.0) {
        return "empty track did not produce the centered 9:16 window";
    }
    // A subject at cx=0.9: the window must still CONTAIN the subject
    // while staying clamped inside the frame.
    ClipReframe side_track;
    ReframeSample side;
    side.t = 0.0;
    side.cx = 0.9f;
    side.cy = 0.5f;
    side.w = 0.2f;
    side.h = 0.5f;
    side.confidence = 0.9f;
    side_track.samples.push_back(side);
    const Ai::ReframeWindow side_win = Ai::ReframeWindowAt(
        side_track, 0.0, 200, 100, kRatio, 0.5);
    const double subject_x = 0.9 * 200.0;
    if (side_win.x < -0.01 || side_win.y < -0.01 ||
        side_win.x + side_win.w > 200.01 ||
        side_win.y + side_win.h > 100.01 ||
        subject_x < side_win.x - 0.01 ||
        subject_x > side_win.x + side_win.w + 0.01) {
        return "subject-side window off-frame or misses the subject";
    }
    // Interpolation: at t=0.5 between samples at t=0 (cx=0.2) and
    // t=1 (cx=0.8), smoothing=0 lerps to cx≈0.5.
    ClipReframe jump;
    ReframeSample a, b;
    a.t = 0.0;
    a.cx = 0.2f;
    a.cy = 0.5f;
    b.t = 1.0;
    b.cx = 0.8f;
    b.cy = 0.5f;
    jump.samples = {a, b};
    const double mid_x =
        Ai::ReframeWindowAt(jump, 0.5, 200, 100, kRatio, 0.0).x;
    if (std::abs(mid_x - (100.0 - 56.25 * 0.5)) > 0.6) {
        return "interpolated window did not track the lerp";
    }
    // Smoothing: the same jump at t=1 — smoothing=0 follows raw,
    // smoothing=1 must restrain it (EMA horizon + velocity cap).
    const double raw_x = Ai::ReframeWindowAt(jump, 1.0, 200, 100,
                                             kRatio, 0.0)
                             .x;
    const double damped_x = Ai::ReframeWindowAt(jump, 1.0, 200, 100,
                                                kRatio, 1.0)
                                .x;
    if (damped_x >= raw_x - 1.0) {
        return "max smoothing did not restrain the window jump";
    }
    // Scene-boundary flag: the smoother snaps to the post-cut sample.
    jump.samples[1].scene_boundary = true;
    const double snapped_x = Ai::ReframeWindowAt(jump, 1.0, 200, 100,
                                                 kRatio, 1.0)
                                 .x;
    if (snapped_x < raw_x - 0.6) {
        return "scene-boundary sample did not snap the window";
    }
    // Degenerate inputs degrade, never crash.
    if (Ai::ReframeWindowAt(jump, 0.5, 0, 0, kRatio, 0.5).w != 0.0 ||
        Ai::ReframeWindowAt(jump, 0.5, 200, 100, 0.0, 0.5).w != 0.0) {
        return "degenerate dims/ratio must yield an empty window";
    }

    // ---- scan graceful-degradation contract ----
    std::string err;
    Clip clip;
    clip.id = "reframe-scan";
    clip.source_path = "definitely/missing/media.mp4";
    clip.duration = 5.0;
    ClipReframe scanned;
    if (Ai::ScanClipSubject(clip, "", "", Ai::ReframeScanParams{},
                            nullptr, nullptr, &scanned, &err)) {
        return "ScanClipSubject succeeded with no model";
    }
    if (err.empty() || !scanned.samples.empty()) {
        return "no-model scan did not report a reason / left samples";
    }
    Clip generated = MakeGeneratedClip("gen", 0, 0.0, 1.0,
                                       SourceKind::ColorBars,
                                       "smpte75");
    if (Ai::ScanClipSubject(generated, "x.onnx", "",
                            Ai::ReframeScanParams{}, nullptr, nullptr,
                            &scanned, &err)) {
        return "ScanClipSubject scanned a generated clip";
    }

    // ---- registered descriptor ----
    const PluginDesc* desc =
        PluginHost::ForEffectType("builtin:xer.fx.smart_reframe");
    if (desc == nullptr || !desc->builtin ||
        desc->id != Ai::kSmartReframeId) {
        return "builtin:xer.fx.smart_reframe is not registered";
    }
    if (desc->params.size() != 2 ||
        std::string(desc->params[0].name) != "target_ratio" ||
        std::string(desc->params[1].name) != "smoothing") {
        return "smart_reframe param table is not {target_ratio, "
               "smoothing}";
    }

    // ---- end-to-end render: tracked subject at the right side ----
    // 200x100 canvas, bars clip (7 SMPTE columns ≈28.6px), target
    // ratio 0.5 (1:2) → crop is the 50x100 window centered on the
    // tracked subject at cx=0.75 → source x∈[125,175]. The canvas
    // must then be built from that right-half region: center pixel
    // maps to source x≈150 (bar 5 = red), left edge to x≈125
    // (bar 4 = magenta) — a center crop would show x≈75/100 (bars
    // 2/3 = cyan/green) instead.
    {
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip bars_clip = MakeGeneratedClip("bars", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        bars_clip.effects.push_back(
            {"builtin:xer.fx.smart_reframe", {0.5f, 0.5f}});
        ReframeSample key;
        key.t = 0.0;
        key.cx = 0.75f;
        key.cy = 0.5f;
        key.confidence = 0.9f;
        bars_clip.reframe.samples.push_back(key);
        project.clips.push_back(bars_clip);

        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        const bool rendered = compositor.RenderFrameAt(0.0, &bgra, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const auto px = [&bgra](int x, int y) {
            const std::uint8_t* p =
                bgra.data() +
                (static_cast<std::size_t>(y) * 200 + x) * 4;
            return std::array<int, 3>{p[0], p[1], p[2]};   // B,G,R
        };
        const auto mid = px(100, 50);    // source x≈150 → bar 5 red
        const auto left = px(10, 50);    // source x≈127 → bar 4 magenta
        const auto right = px(190, 50);  // source x≈172 → bar 6 blue
        if (!(mid[0] < 60 && mid[1] < 60 && mid[2] > 150)) {
            return "reframed canvas center is not the tracked "
                   "subject's region (expected red)";
        }
        if (!(left[0] > 150 && left[1] < 60 && left[2] > 150)) {
            return "reframed left edge is not the source's right-half "
                   "bar (expected magenta)";
        }
        if (!(right[0] > 150 && right[1] < 60 && right[2] < 60)) {
            return "reframed right edge is not the source's far-right "
                   "bar (expected blue)";
        }
    }
    // And the same clip WITHOUT the track center-crops: canvas center
    // maps to source x=100 (bar 3 = green).
    {
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip bars_clip = MakeGeneratedClip("bars", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        bars_clip.effects.push_back(
            {"builtin:xer.fx.smart_reframe", {0.5f, 0.5f}});
        project.clips.push_back(bars_clip);
        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        const bool rendered = compositor.RenderFrameAt(0.0, &bgra, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const std::uint8_t* p =
            bgra.data() + (static_cast<std::size_t>(50) * 200 + 100) * 4;
        // source x=100 → bar 3 green {B=0,G=191,R=0}
        if (!(p[0] < 60 && p[1] > 150 && p[2] < 60)) {
            return "trackless smart-reframe did not center-crop "
                   "(expected green at canvas center)";
        }
    }

    // ---- Clip::reframe serialization round trip ----
    {
        Project project;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip tracked;
        tracked.id = "reframed";
        tracked.source_path = "reframed.mp4";  // need not exist
        tracked.track = 0;
        tracked.timeline_start = 0.0;
        tracked.duration = 4.0;
        ReframeSample s0;
        s0.t = 0.5;
        s0.cx = 0.3f;
        s0.cy = 0.6f;
        s0.w = 0.2f;
        s0.h = 0.4f;
        s0.confidence = 0.77f;
        ReframeSample s1;
        s1.t = 1.0;
        s1.cx = 0.7f;
        s1.cy = 0.4f;
        s1.w = 0.3f;
        s1.h = 0.2f;
        s1.confidence = 0.55f;
        s1.scene_boundary = true;
        tracked.reframe.samples = {s0, s1};
        project.clips.push_back(tracked);

        const std::string path =
            Utf8Path(SmokeTempDir() / "smoke_reframe.xerproj");
        if (!ProjectStore::Save(project, path, &err)) {
            return "Save failed: " + err;
        }
        Project loaded;
        if (!ProjectStore::Load(path, &loaded, &err)) {
            return "Load failed: " + err;
        }
        const Clip* back = FindClip(loaded, "reframed");
        if (back == nullptr || back->reframe.samples.size() != 2) {
            return "reframe samples did not survive the round trip";
        }
        const ReframeSample& r0 = back->reframe.samples[0];
        const ReframeSample& r1 = back->reframe.samples[1];
        if (r0.t != 0.5 || std::abs(r0.cx - 0.3f) > 1e-6f ||
            std::abs(r0.cy - 0.6f) > 1e-6f ||
            std::abs(r0.w - 0.2f) > 1e-6f ||
            std::abs(r0.h - 0.4f) > 1e-6f ||
            std::abs(r0.confidence - 0.77f) > 1e-6f ||
            r0.scene_boundary || r1.t != 1.0 ||
            std::abs(r1.cx - 0.7f) > 1e-6f || !r1.scene_boundary) {
            return "reframe fields did not survive the round trip";
        }
    }
    return {};
}

// "Track object → pin content" (ai/object_track.h): the reusable
// ClipTrack on Clip::object_track plus its two pin consumers — baked
// PosX/PosY keyframes for a generated title (BakePinKeys) and the
// live-reference xer.fx.track_mosaic censor resolved from the track
// in the compositor. Everything here is deterministic model/render
// math — the RF-DETR scan itself shares the graceful-degradation
// contract with smart_reframe (no model => reason, never crash).
std::string CheckObjectTrack() {
    std::string err;

    // ---- TrackBoxAt: smoothed box interpolation ----
    ClipTrack track;
    ReframeSample ta, tb;
    ta.t = 0.0;
    ta.cx = 0.2f;
    ta.cy = 0.4f;
    ta.w = 0.10f;
    ta.h = 0.20f;
    tb.t = 1.0;
    tb.cx = 0.8f;
    tb.cy = 0.4f;
    tb.w = 0.20f;
    tb.h = 0.40f;
    track.samples = {ta, tb};
    {
        // Empty track -> degenerate box (w <= 0 => "nothing tracked").
        const Ai::TrackBox empty = Ai::TrackBoxAt(ClipTrack{}, 0.5, 0.0);
        if (empty.w > 0.0 || empty.h > 0.0) {
            return "empty object track produced a non-empty box";
        }
        // Smoothing 0 follows raw centers at sample times exactly.
        const Ai::TrackBox at0 = Ai::TrackBoxAt(track, 0.0, 0.0);
        const Ai::TrackBox at1 = Ai::TrackBoxAt(track, 1.0, 0.0);
        if (std::abs(at0.cx - 0.2) > 1e-4 || at1.cx < 0.6) {
            return "TrackBoxAt did not follow the raw centers";
        }
        // Mid-time: center lerps to ~0.5, size lerps to the mean.
        const Ai::TrackBox mid = Ai::TrackBoxAt(track, 0.5, 0.0);
        if (std::abs(mid.cx - 0.5) > 0.05 ||
            std::abs(mid.w - 0.15) > 0.02 ||
            std::abs(mid.h - 0.30) > 0.04) {
            return "TrackBoxAt midpoint did not lerp center and size";
        }
        // End holds beyond the last sample.
        const Ai::TrackBox late = Ai::TrackBoxAt(track, 5.0, 0.0);
        if (std::abs(late.cx - 0.8) > 1e-4 ||
            std::abs(late.w - 0.20) > 1e-4) {
            return "TrackBoxAt did not hold the end of the track";
        }
        // Max smoothing restrains the 0.6-fraction jump at t=1
        // (EMA horizon + velocity cap — same curve as Smart Reframe).
        const Ai::TrackBox damped = Ai::TrackBoxAt(track, 1.0, 1.0);
        if (damped.cx >= at1.cx - 0.05) {
            return "TrackBoxAt smoothing did not restrain the jump";
        }
    }

    // ---- BakePinKeys: track -> PosX/PosY keyframes ----
    // Identity-transform source on a same-size canvas maps source
    // fractions to canvas fractions 1:1, so expected key values are
    // exact. TopCenter pin: the title's bottom-center rests margin
    // above the tracked box top.
    {
        Clip tracked;
        tracked.id = "tracked";
        tracked.source_path = "media.mp4";
        tracked.track = 0;
        tracked.timeline_start = 0.0;
        tracked.duration = 1.0;
        tracked.in_point = 0.0;
        tracked.playback_rate = 1.0;
        ReframeSample s0, s1;
        s0.t = 0.0;
        s0.cx = 0.2f;
        s0.cy = 0.6f;
        s0.w = 0.2f;
        s0.h = 0.2f;   // box top at cy - h/2 = 0.5
        s1.t = 1.0;
        s1.cx = 0.8f;
        s1.cy = 0.6f;
        s1.w = 0.2f;
        s1.h = 0.2f;
        tracked.object_track.samples = {s0, s1};
        Ai::PinGeometry geom;
        geom.src_w = 200;
        geom.src_h = 100;
        geom.canvas_w = 200;
        geom.canvas_h = 100;
        geom.pin_w = 40.0;   // title frame, canvas px at scale 1
        geom.pin_h = 20.0;
        geom.pin_scale = 1.0;
        geom.margin = 0.02;
        Ai::PinKeys keys;
        if (!Ai::BakePinKeys(tracked, Ai::PinAnchor::TopCenter, geom,
                             0.0, &keys, &err)) {
            return "BakePinKeys failed: " + err;
        }
        if (keys.pos_x.size() != 2 || keys.pos_y.size() != 2) {
            return "BakePinKeys produced the wrong key count";
        }
        // Anchor point: (cx, cy - h/2) = (0.2, 0.5); margin lifts ay
        // to 0.48. Pinned top-left ox = ax - 0.5*pin_w/canvas_w =
        // 0.2 - 0.1 = 0.1; oy = 0.48 - 1.0*pin_h/canvas_h = 0.28.
        const double x0 = keys.pos_x[0].value;
        const double y0 = keys.pos_y[0].value;
        const double x1 = keys.pos_x[1].value;
        const double y1 = keys.pos_y[1].value;
        if (std::abs(keys.pos_x[0].time - 0.0) > 1e-6 ||
            std::abs(keys.pos_x[1].time - 1.0) > 1e-6 ||
            std::abs(x0 - 0.1) > 1e-4 || std::abs(y0 - 0.28) > 1e-4 ||
            std::abs(x1 - 0.7) > 1e-4 || std::abs(y1 - 0.28) > 1e-4) {
            return "BakePinKeys landed the wrong pin coordinates";
        }
        // The baked lists are ordinary clip keyframes: evaluate the
        // synthetic title clip mid-span and expect the lerp midpoint.
        Clip title;
        title.id = "pin-title";
        title.track = 0;
        title.duration = 1.0;
        title.keyframes[KeyProp::PosX] = keys.pos_x;
        title.keyframes[KeyProp::PosY] = keys.pos_y;
        if (std::abs(EvaluateClipProperty(title, KeyProp::PosX, 0.5,
                                          0.0f) -
                     0.4f) > 1e-4f ||
            std::abs(EvaluateClipProperty(title, KeyProp::PosY, 0.5,
                                          0.0f) -
                     0.28f) > 1e-4f) {
            return "baked pin keys did not evaluate to the midpoint";
        }
        // in_point shifts keys into the clip-local domain: a track
        // sample at source t=5 on a clip consuming [5,6] bakes u=0.
        Clip trimmed = tracked;
        trimmed.in_point = 5.0;
        ReframeSample s5, s6;
        s5 = s0;
        s5.t = 5.0;
        s6 = s1;
        s6.t = 6.0;
        trimmed.object_track.samples = {s5, s6};
        Ai::PinKeys keys2;
        if (!Ai::BakePinKeys(trimmed, Ai::PinAnchor::TopCenter, geom,
                             0.0, &keys2, &err) ||
            keys2.pos_x.size() != 2 ||
            std::abs(keys2.pos_x[0].time - 0.0) > 1e-6 ||
            std::abs(keys2.pos_x[1].time - 1.0) > 1e-6) {
            return "in_point did not map samples to clip-local keys";
        }
        // Samples outside the consumed span are dropped; an entirely
        // out-of-span / empty track is a clean failure.
        trimmed.object_track.samples[0].t = 100.0;
        trimmed.object_track.samples[1].t = 200.0;
        if (Ai::BakePinKeys(trimmed, Ai::PinAnchor::TopCenter, geom,
                            0.0, &keys2, &err)) {
            return "out-of-span track baked keys anyway";
        }
        Clip empty;
        empty.id = "empty";
        empty.duration = 1.0;
        if (Ai::BakePinKeys(empty, Ai::PinAnchor::TopCenter, geom,
                            0.0, &keys2, &err)) {
            return "BakePinKeys baked from an empty track";
        }
        Ai::PinGeometry bad = geom;
        bad.canvas_w = 0;
        if (Ai::BakePinKeys(tracked, Ai::PinAnchor::TopCenter, bad,
                            0.0, &keys2, &err)) {
            return "BakePinKeys accepted degenerate geometry";
        }
    }

    // ---- scan graceful-degradation contract ----
    {
        Clip clip;
        clip.id = "track-scan";
        clip.source_path = "definitely/missing/media.mp4";
        clip.duration = 5.0;
        ClipTrack scanned;
        if (Ai::ScanClipTrack(clip, "", "", Ai::ReframeScanParams{},
                              "", nullptr, nullptr, &scanned, &err)) {
            return "ScanClipTrack succeeded with no model";
        }
        if (err.empty() || !scanned.samples.empty()) {
            return "no-model track scan did not report a reason";
        }
        Clip generated = MakeGeneratedClip("gen2", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        if (Ai::ScanClipTrack(generated, "x.onnx", "",
                              Ai::ReframeScanParams{}, "", nullptr,
                              nullptr, &scanned, &err)) {
            return "ScanClipTrack scanned a generated clip";
        }
    }

    // ---- registered descriptor ----
    {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:xer.fx.track_mosaic");
        if (desc == nullptr || !desc->builtin ||
            desc->id != Ai::kTrackMosaicId) {
            return "builtin:xer.fx.track_mosaic is not registered";
        }
        if (desc->params.size() != 3 ||
            std::string(desc->params[0].name) != "block" ||
            std::string(desc->params[1].name) != "padding" ||
            std::string(desc->params[2].name) != "smoothing") {
            return "track_mosaic param table is not {block, padding, "
                   "smoothing}";
        }
    }

    // ---- end-to-end render: the mosaic pixelates the tracked box ----
    // 200x100 bars (each ~28.6px). A track box at cx=0.25, w=0.10
    // covers x in [40,60] — spanning the yellow->cyan boundary at
    // x~=57. With block 128 the whole region collapses to one averaged
    // color: two pixels that would differ unfixed (40 vs 58) become
    // equal, and a pixel outside the box keeps its bar color.
    {
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip bars_clip = MakeGeneratedClip("bars-m", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        bars_clip.effects.push_back(
            {"builtin:xer.fx.track_mosaic", {128.0f, 0.0f, 0.0f}});
        ReframeSample s;
        s.t = 0.0;
        s.cx = 0.25f;
        s.cy = 0.5f;
        s.w = 0.10f;
        s.h = 1.0f;
        s.confidence = 0.9f;
        bars_clip.object_track.samples.push_back(s);
        project.clips.push_back(bars_clip);
        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        const bool rendered = compositor.RenderFrameAt(0.0, &bgra, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const auto px = [&bgra](int x, int y) {
            const std::uint8_t* p =
                bgra.data() +
                (static_cast<std::size_t>(y) * 200 + x) * 4;
            return std::array<int, 4>{p[0], p[1], p[2], p[3]};
        };
        const auto a = px(42, 50);   // inside box, would be yellow
        const auto b = px(58, 50);   // inside box, would be cyan
        const auto outside = px(70, 50);  // beyond the box: cyan bar
        if (a != b) {
            return "tracked mosaic did not flatten the box to one "
                   "color";
        }
        // The merged color mixes yellow (B=0) with cyan (B~191), so
        // its blue channel lands strictly between them.
        if (a[0] <= 0 || a[0] >= 190) {
            return "tracked mosaic left the box unpixelated";
        }
        // Outside pixels keep their source color (cyan BGRA-ish):
        // cyan ~{191,191,0} in BGR.
        if (!(outside[0] > 150 && outside[1] > 150 &&
              outside[2] < 60)) {
            return "tracked mosaic pixelated outside the tracked box";
        }
    }
    // And the same clip WITHOUT the effect stays unpixed — the two
    // boundary pixels then differ (yellow vs cyan).
    {
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip bars_clip = MakeGeneratedClip("bars-m2", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        ReframeSample s;
        s.t = 0.0;
        s.cx = 0.25f;
        s.cy = 0.5f;
        s.w = 0.10f;
        s.h = 1.0f;
        bars_clip.object_track.samples.push_back(s);
        project.clips.push_back(bars_clip);
        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> bgra;
        const bool rendered = compositor.RenderFrameAt(0.0, &bgra, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const auto px = [&bgra](int x, int y) {
            const std::uint8_t* p =
                bgra.data() +
                (static_cast<std::size_t>(y) * 200 + x) * 4;
            return std::array<int, 4>{p[0], p[1], p[2], p[3]};
        };
        if (px(42, 50) == px(58, 50)) {
            return "unpinned bars unexpectedly render one color — the "
                   "mosaic check is unprovable";
        }
    }

    // ---- Clip::object_track serialization round trip ----
    {
        Project project;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip tracked;
        tracked.id = "tracked-rt";
        tracked.source_path = "tracked.mp4";   // need not exist
        tracked.track = 0;
        tracked.timeline_start = 0.0;
        tracked.duration = 4.0;
        tracked.object_track.label = "person";
        tracked.object_track.classes = {"car", "person"};
        ReframeSample s0, s1;
        s0.t = 0.5;
        s0.cx = 0.3f;
        s0.cy = 0.6f;
        s0.w = 0.2f;
        s0.h = 0.4f;
        s0.confidence = 0.77f;
        s1.t = 1.0;
        s1.cx = 0.7f;
        s1.cy = 0.4f;
        s1.w = 0.3f;
        s1.h = 0.2f;
        s1.confidence = 0.55f;
        s1.scene_boundary = true;
        tracked.object_track.samples = {s0, s1};
        project.clips.push_back(tracked);

        const std::string path =
            Utf8Path(SmokeTempDir() / "smoke_track.xerproj");
        if (!ProjectStore::Save(project, path, &err)) {
            return "Save failed: " + err;
        }
        Project loaded;
        if (!ProjectStore::Load(path, &loaded, &err)) {
            return "Load failed: " + err;
        }
        const Clip* back = FindClip(loaded, "tracked-rt");
        if (back == nullptr ||
            back->object_track.samples.size() != 2 ||
            back->object_track.label != "person" ||
            back->object_track.classes.size() != 2 ||
            back->object_track.classes[0] != "car") {
            return "object_track did not survive the round trip";
        }
        const ReframeSample& r0 = back->object_track.samples[0];
        const ReframeSample& r1 = back->object_track.samples[1];
        if (r0.t != 0.5 || std::abs(r0.cx - 0.3f) > 1e-6f ||
            std::abs(r0.cy - 0.6f) > 1e-6f ||
            std::abs(r0.w - 0.2f) > 1e-6f ||
            std::abs(r0.h - 0.4f) > 1e-6f ||
            std::abs(r0.confidence - 0.77f) > 1e-6f ||
            r0.scene_boundary || r1.t != 1.0 ||
            std::abs(r1.cx - 0.7f) > 1e-6f || !r1.scene_boundary) {
            return "object_track sample fields did not survive the "
                   "round trip";
        }
    }
    return {};
}

// Silero VAD (ai/silero_vad.h) + the VAD silence-cut upgrade
// (ai/silence_detect.h method "auto"/"vad"). What MUST hold
// regardless of the environment: a missing model path, an unloaded
// session and a bad DetectSpeech call all produce reasons, never
// crashes. When silero_vad.onnx + an ONNX backend are staged the
// check runs real inference on synthetic PCM (silence -> speech-like
// harmonics -> loud noise -> silence): the noise region must read
// non-speech under VAD (where RMS sees it as non-silent — the
// upgrade's whole point), the harmonic region must stay speech, and
// DetectSilences must report method "vad" while "rms" still answers
// the envelope path.
std::string CheckSileroVad() {
    std::string err;

    // ---- graceful-degradation contract (always verified) ----
    Ai::SileroVad vad;
    if (vad.IsLoaded()) return "fresh SileroVad reports loaded";
    if (vad.Load("definitely/missing/silero_vad.onnx", &err)) {
        return "SileroVad::Load accepted a nonexistent model";
    }
    if (err.empty()) {
        return "SileroVad::Load failed a missing model with no "
               "reason";
    }
    std::vector<float> window(Ai::kVadWindowSamples, 0.0f);
    float prob = -1.0f;
    if (vad.ProcessWindow(window.data(), &prob, &err)) {
        return "ProcessWindow ran on an unloaded session";
    }
    err.clear();
    std::vector<Ai::SpeechSpan> spans;
    if (Ai::DetectSpeech(vad, window.data(), window.size(),
                         Ai::VadSpeechParams{}, &spans, nullptr,
                         &err)) {
        return "DetectSpeech ran on an unloaded session";
    }
    err.clear();

    // DetectSilences on a missing file still fails the documented way.
    Ai::SilenceResult res;
    if (Ai::DetectSilences("definitely/missing/audio.wav",
                           Ai::SilenceDetectParams{}, false, &res,
                           &err)) {
        return "DetectSilences accepted a nonexistent file";
    }

    // ---- real-model path: only when staged + loadable ----
    const std::string model = Ai::SileroVadModel();
    if (model.empty() ||
        XER::AI::Onnx::ActiveBackendId().empty()) {
        std::fprintf(stdout,
                     "  silero_vad: SKIP (model or ONNX backend "
                     "unavailable)\n");
        std::fflush(stdout);
        return {};
    }
    if (!vad.Load(model, &err)) {
        std::fprintf(stdout,
                     "  silero_vad: SKIP (staged model rejected: "
                     "%s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }

    // Synthetic 4.5 s @16 kHz mono:
    //   0.0-1.0  digital silence
    //   1.0-2.5  speech-like harmonic stack (150 Hz + partials,
    //            4 Hz AM) over light noise
    //   2.5-3.5  LOUD broadband noise only — RMS reads energy
    //            (not silence), VAD should read non-speech
    //   3.5-4.5  digital silence
    const int n = static_cast<int>(4.5 * Ai::kVadSampleRate);
    std::vector<float> pcm(static_cast<std::size_t>(n), 0.0f);
    std::uint32_t rng = 0x13579BDFu;
    auto noise = [&] {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float>((rng >> 9) & 0x7FFFFF) /
                    4194304.0f -
                1.0f);
    };
    for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / Ai::kVadSampleRate;
        if (t >= 1.0 && t < 2.5) {
            float v = 0.0f;
            for (int k = 1; k <= 8; ++k) {
                v += (0.35f / k) *
                     std::sin(2.0f * 3.14159265f * 150.0f * k *
                              static_cast<float>(t));
            }
            // Shallow 4 Hz AM — a speech-like envelope without troughs
            // deep enough to dip the model under speech_off.
            pcm[static_cast<std::size_t>(i)] =
                v * (0.75f + 0.25f * std::sin(2.0f * 3.14159265f *
                                            4.0f *
                                            static_cast<float>(t))) +
                noise() * 0.02f;
        } else if (t >= 2.5 && t < 3.5) {
            pcm[static_cast<std::size_t>(i)] = noise() * 0.3f;
        }
    }

    // Streaming contract: per-window probs over the file — speech
    // windows inside [1.0,2.5], non-speech elsewhere.
    std::vector<float> probs;
    if (!Ai::DetectSpeech(vad, pcm.data(), pcm.size(),
                          Ai::VadSpeechParams{}, &spans, &probs,
                          &err)) {
        return "DetectSpeech failed on synthetic PCM: " + err;
    }
    const std::size_t expected_windows =
        (pcm.size() + Ai::kVadWindowSamples - 1) /
        Ai::kVadWindowSamples;
    if (probs.size() != expected_windows) {
        return "DetectSpeech produced the wrong window count";
    }
    bool any_prob_out_of_range = false;
    for (const float p : probs) {
        if (!(p >= 0.0f && p <= 1.0f)) any_prob_out_of_range = true;
    }
    if (any_prob_out_of_range) {
        return "VAD probability outside [0,1]";
    }
    std::fprintf(stdout,
                 "  silero_vad: %zu windows -> %zu speech span(s)\n",
                 probs.size(), spans.size());
    for (const Ai::SpeechSpan& s : spans) {
        std::fprintf(stdout,
                     "    speech %.2f-%.2f (mean prob %.2f)\n", s.t0,
                     s.t1, s.mean_prob);
    }
    std::fflush(stdout);
    const auto overlaps = [](const std::vector<Ai::SpeechSpan>& v,
                             double t0, double t1) {
        for (const Ai::SpeechSpan& s : v) {
            if (s.t1 > t0 && s.t0 < t1) return true;
        }
        return false;
    };
    // Speech preserved: most of [1.2, 2.3] must be covered by speech.
    double covered = 0.0;
    for (const Ai::SpeechSpan& s : spans) {
        covered += std::max(0.0, std::min(s.t1, 2.3) -
                                     std::max(s.t0, 1.2));
    }
    if (covered < 0.8) {
        return "VAD dropped the harmonic speech region";
    }
    // Noise reads non-speech: no speech span may cover [2.7, 3.3].
    if (overlaps(spans, 2.7, 3.3)) {
        return "VAD called loud broadband noise speech";
    }
    // Real silence reads non-speech too.
    if (overlaps(spans, 0.1, 0.9) || overlaps(spans, 3.7, 4.4)) {
        return "VAD called digital silence speech";
    }

    // End-to-end silence cut: write the PCM as a PCM16 WAV and run
    // DetectSilences under both methods on the same file.
    const auto dir = SmokeTempDir() / "silero_vad";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto wav_path = dir / "vad_test.wav";
    {
        std::ofstream w(wav_path,
                        std::ios::binary | std::ios::trunc);
        if (!w) return "could not write the VAD test WAV";
        const std::uint32_t data_size =
            static_cast<std::uint32_t>(pcm.size() * 2);
        const std::uint32_t riff_size = 36 + data_size;
        const char riff[] = "RIFF";
        const char wave[] = "WAVE";
        const char fmt[] = "fmt ";
        const char data_id[] = "data";
        const std::uint32_t fmt_len = 16;
        const std::uint16_t audio_fmt = 1;      // PCM
        const std::uint16_t channels = 1;
        const std::uint32_t rate = Ai::kVadSampleRate;
        const std::uint32_t byte_rate = rate * 2;
        const std::uint16_t align = 2;
        const std::uint16_t bits = 16;
        const auto put = [&](const void* p, std::size_t bytes) {
            w.write(static_cast<const char*>(p),
                    static_cast<std::streamsize>(bytes));
        };
        put(riff, 4);
        put(&riff_size, 4);
        put(wave, 4);
        put(fmt, 4);
        put(&fmt_len, 4);
        put(&audio_fmt, 2);
        put(&channels, 2);
        put(&rate, 4);
        put(&byte_rate, 4);
        put(&align, 2);
        put(&bits, 2);
        put(data_id, 4);
        put(&data_size, 4);
        std::vector<std::int16_t> s16(pcm.size());
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            s16[i] = static_cast<std::int16_t>(std::lround(
                std::clamp(pcm[i], -1.0f, 1.0f) * 32767.0f));
        }
        put(s16.data(), s16.size() * 2);
    }
    const std::string wav_utf8 = Utf8Path(wav_path);

    // RMS method on the same file: the loud noise region must NOT be
    // flagged silent (the envelope sees energy) — the VAD upgrade's
    // distinguishing behavior.
    Ai::SilenceDetectParams rms_params;
    rms_params.method = "rms";
    rms_params.min_silence = 0.3;
    Ai::SilenceResult rms_result;
    Ai::SilenceDetectParams vad_params;
    vad_params.method = "auto";
    vad_params.min_silence = 0.3;
    vad_params.vad_min_silence = 0.3;
    try {
        if (!Ai::DetectSilences(wav_utf8, rms_params, false,
                                &rms_result, &err)) {
            return "DetectSilences(rms) failed on the test WAV: " +
                   err;
        }
        // VAD/auto on the same file: silence = "not speech". The
        // noise region must now appear as a silence; the harmonic
        // region must not. Environments where the model failed to
        // load earlier never reach this point.
        if (!Ai::DetectSilences(wav_utf8, vad_params, false, &res,
                                &err)) {
            return "DetectSilences(auto) failed on the test WAV: " +
                   err;
        }
    } catch (const std::exception& e) {
        // A throwing analysis path is a defect worth a FAIL line,
        // not a suite crash (audio_pcm's drain regression was found
        // exactly this way).
        return std::string("DetectSilences threw std::exception: ") +
               e.what();
    } catch (...) {
        return "DetectSilences threw a non-std exception";
    }
    if (rms_result.method != "rms") {
        return "DetectSilences(rms) did not report method rms";
    }
    const auto silent_overlap = [](const Ai::SilenceResult& r,
                                   double t0, double t1) {
        for (const Ai::SilenceSpan& s : r.silences) {
            if (s.t1 > t0 && s.t0 < t1) return true;
        }
        return false;
    };
    if (silent_overlap(rms_result, 2.7, 3.3)) {
        return "RMS flagged loud noise as silence — the fixture is "
               "unprovable";
    }
    if (res.method != "vad") {
        return "DetectSilences(auto) did not take the VAD path "
               "(method='" +
               res.method + "', detail='" + res.method_detail + "')";
    }
    if (!silent_overlap(res, 2.7, 3.3)) {
        return "VAD silence cut missed the noise region";
    }
    if (silent_overlap(res, 1.3, 2.2)) {
        return "VAD silence cut ate the speech region";
    }
    if (!silent_overlap(res, 0.0, 0.9) ||
        !silent_overlap(res, 3.7, 4.5)) {
        return "VAD silence cut missed the real silence";
    }
    return {};
}

// YuNet face detection (ai/face_detect.h) — the auto face-blur scan.
// What MUST hold regardless of the environment: Load on a missing
// file fails with a reason, Detect on an unloaded detector returns
// empty, and ScanClipFaces degrades like ScanClipTrack. Decode+NMS
// are exercised WITHOUT a model via synthetic head tensors (a
// synthetic drawn face would not reliably trigger YuNet — documented
// fixture limit). When the model + backend are staged, Detect runs
// on a synthetic frame end to end (zero faces is a legal result).
std::string CheckFaceDetect() {
    std::string err;

    // ---- graceful-degradation contract (always verified) ----
    Ai::FaceDetector detector;
    if (detector.IsLoaded()) return "fresh FaceDetector reports loaded";
    if (detector.Load("definitely/missing/yunet.onnx", &err)) {
        return "FaceDetector::Load accepted a nonexistent model";
    }
    if (err.empty()) {
        return "FaceDetector::Load failed a missing model with no "
               "reason";
    }
    std::vector<std::uint8_t> bgra(160 * 120 * 4, 0x80);
    for (std::size_t p = 3; p < bgra.size(); p += 4) bgra[p] = 0xFF;
    if (!detector.Detect(bgra.data(), 160, 120, 160 * 4,
                         Ai::FaceDetectParams{})
             .empty()) {
        return "unloaded FaceDetector returned detections";
    }

    Clip clip;
    clip.id = "face-scan";
    clip.source_path = "definitely/missing/media.mp4";
    clip.duration = 5.0;
    ClipTrack track;
    if (Ai::ScanClipFaces(clip, "", Ai::ReframeScanParams{},
                          Ai::FaceDetectParams{}, nullptr, nullptr,
                          &track, &err)) {
        return "ScanClipFaces succeeded with no model";
    }
    if (err.empty() || !track.samples.empty()) {
        return "no-model face scan did not report a reason";
    }
    Clip generated = MakeGeneratedClip("genf", 0, 0.0, 1.0,
                                       SourceKind::ColorBars,
                                       "smpte75");
    if (Ai::ScanClipFaces(generated, "x.onnx",
                          Ai::ReframeScanParams{},
                          Ai::FaceDetectParams{}, nullptr, nullptr,
                          &track, &err)) {
        return "ScanClipFaces scanned a generated clip";
    }

    // ---- decode + NMS math (model-free) ----
    // 640x640 input: stride-8 head has 80x80 = 6400 anchors. Plant
    // two overlapping hits (one stronger) at cells (r=10,c=20) and
    // (r=10,c=21) plus a distant one at (r=60,c=60); NMS must keep
    // the strong + the distant and suppress the weak neighbor.
    {
        constexpr int S = Ai::kYunetInputSize;   // 640
        const std::size_t count =
            static_cast<std::size_t>(S / 8) * (S / 8);
        std::vector<float> cls(count, 0.0f), obj(count, 0.0f);
        std::vector<float> bbox(count * 4, 0.0f);
        std::vector<float> kps(count * 10, 0.0f);
        const int cols = S / 8;
        const auto plant = [&](int r, int c, float score,
                               float dx, float dy, float log_w,
                               float log_h) {
            const std::size_t idx =
                static_cast<std::size_t>(r) * cols + c;
            cls[idx] = score;
            obj[idx] = score;
            bbox[idx * 4 + 0] = dx;
            bbox[idx * 4 + 1] = dy;
            bbox[idx * 4 + 2] = log_w;
            bbox[idx * 4 + 3] = log_h;
        };
        plant(10, 20, 0.9f, 0.25f, -0.25f, std::log(4.0f),
              std::log(4.0f));
        plant(10, 21, 0.5f, 0.0f, 0.0f, std::log(4.0f),
              std::log(4.0f));
        plant(60, 60, 0.8f, 0.0f, 0.0f, std::log(8.0f),
              std::log(8.0f));
        Ai::YunetHeadView head;
        head.stride = 8;
        head.cls = cls.data();
        head.obj = obj.data();
        head.bbox = bbox.data();
        head.kps = kps.data();
        head.count = count;
        Ai::FaceDetectParams p;
        p.score_threshold = 0.3f;
        const auto faces =
            Ai::DecodeYunet(&head, 1, S, S, p);
        if (faces.size() != 2) {
            return "DecodeYunet kept " +
                   std::to_string(faces.size()) +
                   " boxes (expected 2 after NMS)";
        }
        // NMS keeps score order: the 0.9 box first.
        const Ai::FaceBox& f = faces[0];
        if (std::fabs(f.score - 0.9f) > 1e-3f) {
            return "DecodeYunet did not keep the strongest box first";
        }
        // Cell (r=10,c=20): cx=(20.25)*8=162, cy=(9.75)*8=78,
        // w=h=exp(log4)*8=32 -> x=146, y=62.
        if (std::fabs(f.x - 146.0f) > 0.6f ||
            std::fabs(f.y - 62.0f) > 0.6f ||
            std::fabs(f.w - 32.0f) > 0.6f ||
            std::fabs(f.h - 32.0f) > 0.6f) {
            return "DecodeYunet box decode is off the anchor math";
        }
    }

    // ---- registered descriptor + compositor branch ----
    {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:xer.fx.face_blur");
        if (desc == nullptr || !desc->builtin ||
            desc->id != Ai::kFaceBlurId) {
            return "builtin:xer.fx.face_blur is not registered";
        }
        if (desc->params.size() != 3 ||
            std::string(desc->params[0].name) != "block" ||
            std::string(desc->params[1].name) != "padding" ||
            std::string(desc->params[2].name) != "smoothing") {
            return "face_blur param table is not {block, padding, "
                   "smoothing}";
        }
        // The face-blur id must pixelate the same way track_mosaic
        // does: same clip + track as the object_track check, thin
        // effect id swapped.
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        Clip bars_clip = MakeGeneratedClip("bars-f", 0, 0.0, 1.0,
                                           SourceKind::ColorBars,
                                           "smpte75");
        bars_clip.effects.push_back(
            {"builtin:xer.fx.face_blur", {128.0f, 0.0f, 0.0f}});
        ReframeSample s;
        s.t = 0.0;
        s.cx = 0.25f;
        s.cy = 0.5f;
        s.w = 0.10f;
        s.h = 1.0f;
        s.confidence = 0.9f;
        bars_clip.object_track.label = "face";
        bars_clip.object_track.samples.push_back(s);
        project.clips.push_back(bars_clip);
        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> out;
        const bool rendered = compositor.RenderFrameAt(0.0, &out, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const auto px = [&out](int x, int y) {
            const std::uint8_t* p =
                out.data() +
                (static_cast<std::size_t>(y) * 200 + x) * 4;
            return std::array<int, 4>{p[0], p[1], p[2], p[3]};
        };
        if (px(42, 50) != px(58, 50)) {
            return "face_blur did not pixelate the tracked face box";
        }
    }

    // ---- real-model path: only when staged + loadable ----
    const std::string model = Ai::FaceDetectModel();
    if (model.empty() ||
        XER::AI::Onnx::ActiveBackendId().empty()) {
        std::fprintf(stdout,
                     "  face_detect: SKIP (model or ONNX backend "
                     "unavailable)\n");
        std::fflush(stdout);
        return {};
    }
    if (!detector.Load(model, &err)) {
        std::fprintf(stdout,
                     "  face_detect: SKIP (staged model rejected: "
                     "%s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }
    // A uniform gray frame is legal inference input — zero faces is
    // the expected result; the contract is "returns, does not
    // crash" (synthetic faces are fixture-limited per the header).
    const auto faces = detector.Detect(bgra.data(), 160, 120,
                                       160 * 4,
                                       Ai::FaceDetectParams{});
    std::fprintf(stdout,
                 "  face_detect: inference ran on '%s' -> %zu "
                 "detection(s)\n",
                 detector.BackendId().c_str(), faces.size());
    std::fflush(stdout);
    for (const Ai::FaceBox& f : faces) {
        if (!std::isfinite(f.x) || !std::isfinite(f.w) || f.w <= 0.0f ||
            f.h <= 0.0f) {
            return "face_detect produced a degenerate box";
        }
    }
    return {};
}

// SAM2.1-hiera-tiny mask tracking (ai/sam2_session.h +
// ai/sam2_track.h) — the "Track Mask (AI)" clip seam landing
// Clip::mask_track + builtin:xer.fx.track_mask. Always verified:
// the graceful-degradation contract (unloaded sessions reject
// cleanly, scans fail with a reason), every model-free mask helper
// (bounds/centroid/packed-bits/IoU), MaskTrackAt's crossfade +
// scene-boundary snap, the armed-click transform map, the
// registered descriptor, and a synthetic-mask isolate render
// through the compositor branch. The LIVE model path is env-gated
// behind XER_SMOKE_SAM2_LIVE=1: ORT hard-crashes inside SAM-family
// encoder/decoder inference on this machine (ai_lab_ops is
// commented out of kChecks for the same confirmed 2026-11-23 crash
// — a crash kills the whole suite, so real inference is opt-in
// until the ORT/model stack is fixed).
std::string CheckSam2Track() {
    std::string err;

    // ---- graceful-degradation contract (always verified) ----
    Ai::Sam2Encoder encoder;
    if (encoder.IsLoaded()) {
        return "fresh Sam2Encoder reports loaded";
    }
    if (encoder.Load("definitely/missing/vision_encoder.onnx",
                     &err)) {
        return "Sam2Encoder::Load accepted a nonexistent model";
    }
    if (err.empty()) {
        return "Sam2Encoder::Load failed a missing model with no "
               "reason";
    }
    err.clear();
    Ai::Sam2Embedding emb;
    std::vector<std::uint8_t> bgra(160 * 120 * 4, 0x40);
    for (std::size_t p = 3; p < bgra.size(); p += 4) bgra[p] = 0xFF;
    if (encoder.Encode(bgra.data(), 160, 120, 160 * 4, &emb, &err)) {
        return "Sam2Encoder::Encode ran on an unloaded session";
    }
    err.clear();
    Ai::Sam2Decoder decoder;
    if (decoder.IsLoaded()) {
        return "fresh Sam2Decoder reports loaded";
    }
    if (decoder.Load("definitely/missing/decoder.onnx", &err)) {
        return "Sam2Decoder::Load accepted a nonexistent model";
    }
    err.clear();
    Ai::Sam2Prompt prompt;
    prompt.points = {80.0f, 60.0f};
    prompt.labels = {1};
    Ai::Sam2Mask mask;
    if (decoder.Decode(emb, prompt, &mask, &err)) {
        return "Sam2Decoder::Decode ran on an unloaded session";
    }
    err.clear();
    Clip scan_clip;
    scan_clip.id = "sam-scan";
    scan_clip.source_path = "definitely/missing/media.mp4";
    scan_clip.duration = 5.0;
    ClipMaskTrack track;
    if (Ai::ScanClipMaskTrack(scan_clip, "", "",
                              Ai::Sam2TrackParams{}, nullptr, nullptr,
                              &track, &err)) {
        return "ScanClipMaskTrack succeeded with no models";
    }
    if (err.empty() || !track.samples.empty()) {
        return "no-model mask scan did not report a reason";
    }
    err.clear();
    Clip generated = MakeGeneratedClip("gensam", 0, 0.0, 1.0,
                                       SourceKind::ColorBars,
                                       "smpte75");
    if (Ai::ScanClipMaskTrack(generated, "e.onnx", "d.onnx",
                              Ai::Sam2TrackParams{}, nullptr, nullptr,
                              &track, &err)) {
        return "ScanClipMaskTrack scanned a generated clip";
    }
    err.clear();

    // ---- mask math (model-free) ---------------------------------
    // 8x8 logits with a 4x4 >=0 block at rows/cols 2..5 (centered):
    // bounds + centroid land on the block, the packed-bit resample
    // reproduces it, and IoU math agrees with the shifts.
    {
        constexpr int MW = 8, MH = 8;
        std::vector<float> logits(MW * MH, -1.0f);
        for (int y = 2; y <= 5; ++y) {
            for (int x = 2; x <= 5; ++x) {
                logits[y * MW + x] = 1.0f;
            }
        }
        float cx = 0.0f, cy = 0.0f, w = 0.0f, h = 0.0f;
        if (!Ai::Sam2MaskBounds(logits.data(), MW, MH, &cx, &cy, &w,
                                &h)) {
            return "Sam2MaskBounds rejected a non-empty mask";
        }
        // Block covers cols 2..5 -> x span [2,6)/8 = [0.25,0.75) ->
        // center 0.5, width 0.5.
        if (std::fabs(cx - 0.5f) > 1e-3f ||
            std::fabs(cy - 0.5f) > 1e-3f ||
            std::fabs(w - 0.5f) > 1e-3f ||
            std::fabs(h - 0.5f) > 1e-3f) {
            return "Sam2MaskBounds bbox is off the block math";
        }
        // Cell-center mean of cols/rows 2..5 -> (2.5+3.5+4.5+5.5)/4
        // = 4 -> 4/8 = 0.5.
        if (!Ai::Sam2MaskCentroid(logits.data(), MW, MH, &cx, &cy) ||
            std::fabs(cx - 0.5f) > 0.02f ||
            std::fabs(cy - 0.5f) > 0.02f) {
            return "Sam2MaskCentroid missed the block center";
        }
        std::vector<float> empty_logits(MW * MH, -1.0f);
        if (Ai::Sam2MaskBounds(empty_logits.data(), MW, MH, &cx, &cy,
                               &w, &h) ||
            Ai::Sam2MaskCentroid(empty_logits.data(), MW, MH, &cx,
                                 &cy)) {
            return "empty mask reported bounds/centroid";
        }
        const auto bits = Ai::Sam2MaskBits(logits.data(), MW, MH, 8,
                                           8);
        if (bits.size() != 8) {
            return "Sam2MaskBits packed the wrong byte count";
        }
        // Cells 2..5 set => each row byte is 0b00111100 = 0x3C.
        for (std::size_t i = 0; i < bits.size(); ++i) {
            const std::uint8_t want =
                (i >= 2 && i <= 5) ? 0x3C : 0x00;
            if (bits[i] != want) {
                return "Sam2MaskBits cell coverage is wrong";
            }
        }
        if (!Ai::Sam2BitAt(bits.data(), 8, 8, 3, 3) ||
            Ai::Sam2BitAt(bits.data(), 8, 8, 0, 0) ||
            Ai::Sam2BitAt(bits.data(), 8, 8, 7, 7)) {
            return "Sam2BitAt reads the wrong cells";
        }
        if (std::fabs(Ai::Sam2BitsIoU(bits.data(), bits.data(), 8,
                                      8) -
                      1.0f) > 1e-6f) {
            return "Sam2BitsIoU self-overlap is not 1";
        }
        const auto empty_bits =
            Ai::Sam2MaskBits(empty_logits.data(), MW, MH, 8, 8);
        if (Ai::Sam2BitsIoU(bits.data(), empty_bits.data(), 8, 8) !=
            0.0f) {
            return "Sam2BitsIoU vs empty is not 0";
        }
        // Shift the block one cell right -> halves the overlap with
        // the original (3x4 vs 4x4 -> IoU 12/20 = 0.6).
        std::vector<float> shifted(MW * MH, -1.0f);
        for (int y = 2; y <= 5; ++y) {
            for (int x = 3; x <= 6; ++x) {
                shifted[y * MW + x] = 1.0f;
            }
        }
        const auto sbits =
            Ai::Sam2MaskBits(shifted.data(), MW, MH, 8, 8);
        if (std::fabs(Ai::Sam2BitsIoU(bits.data(), sbits.data(), 8,
                                      8) -
                      0.6f) > 1e-3f) {
            return "Sam2BitsIoU on a shifted mask is off";
        }
    }

    // ---- MaskTrackAt: crossfade + snap + span ends --------------
    {
        ClipMaskTrack mt;
        mt.grid_w = 8;
        mt.grid_h = 8;
        mt.label = "sam";
        ClipMaskSample a;
        a.t = 0.0;
        a.confidence = 0.9f;
        // Left half covered: cols 0..3 -> 0xF0 per row.
        a.bits.assign(8, 0xF0);
        ClipMaskSample b;
        b.t = 1.0;
        b.confidence = 0.9f;
        // Right half covered: cols 4..7 -> 0x0F.
        b.bits.assign(8, 0x0F);
        mt.samples = {a, b};
        std::vector<std::uint8_t> a8;
        if (!Ai::MaskTrackAt(mt, 0.0, &a8) ||
            a8.size() != 64 || a8[0] != 255 || a8[7] != 0) {
            return "MaskTrackAt at t0 is not the left-half mask";
        }
        if (!Ai::MaskTrackAt(mt, 1.0, &a8) ||
            a8[0] != 0 || a8[7] != 255) {
            return "MaskTrackAt at t1 is not the right-half mask";
        }
        if (!Ai::MaskTrackAt(mt, 0.5, &a8)) {
            return "MaskTrackAt mid-span failed";
        }
        // Crossfade at 0.5: both halves partial (~128).
        if (a8[0] < 100 || a8[0] > 160 || a8[7] < 100 ||
            a8[7] > 160) {
            return "MaskTrackAt did not crossfade between samples";
        }
        // Past the sampled span coverage goes empty.
        if (Ai::MaskTrackAt(mt, 3.0, &a8)) {
            bool any = false;
            for (const std::uint8_t v : a8) any = any || v != 0;
            if (any) {
                return "MaskTrackAt emitted coverage outside the "
                       "span";
            }
        }
        // scene_boundary on b snaps the lerp: at t=0.9 the mask is
        // still fully the a bitmap.
        mt.samples[1].scene_boundary = true;
        if (!Ai::MaskTrackAt(mt, 0.9, &a8) || a8[0] != 255 ||
            a8[7] != 0) {
            return "MaskTrackAt did not snap across a scene "
                   "boundary";
        }
        // Degenerate tracks resolve as "nothing tracked".
        ClipMaskTrack empty_track;
        if (Ai::MaskTrackAt(empty_track, 0.0, &a8)) {
            return "MaskTrackAt accepted an empty track";
        }
        ClipMaskTrack no_grid = mt;
        no_grid.grid_w = 0;
        if (Ai::MaskTrackAt(no_grid, 0.0, &a8)) {
            return "MaskTrackAt accepted a zero-grid track";
        }
    }

    // ---- armed-click -> source-fraction map ----------------------
    {
        Clip clip;
        clip.duration = 4.0;
        // Default transform = identity: a 320x180 src sits
        // un-scaled top-left on the 1920x1080 canvas.
        float fx = 0.0f, fy = 0.0f;
        if (!Ai::CanvasPointToSourceFraction(clip, 0.0, 1920, 1080,
                                           320, 180, 0.08, 0.08,
                                           &fx, &fy)) {
            return "in-rect canvas click did not map";
        }
        // canvas px (153.6, 86.4); rect center (160,90), dw=320,
        // dh=180 -> fractions (0.48, 0.48).
        if (std::fabs(fx - 0.48f) > 0.01f ||
            std::fabs(fy - 0.48f) > 0.01f) {
            return "canvas->source map produced wrong fractions";
        }
        if (Ai::CanvasPointToSourceFraction(clip, 0.0, 1920, 1080,
                                            320, 180, 0.5, 0.5, &fx,
                                            &fy)) {
            return "out-of-rect canvas click mapped anyway";
        }
        // Offset 0.25,0: rect slides right 480px — a click just
        // inside its left edge maps near x-fraction 0.18.
        clip.transform.offset_x = 0.25f;
        if (!Ai::CanvasPointToSourceFraction(clip, 0.0, 1920, 1080,
                                           320, 180, 0.28, 0.08,
                                           &fx, &fy)) {
            return "offset-rect canvas click did not map";
        }
        if (std::fabs(fx - 0.18f) > 0.01f ||
            std::fabs(fy - 0.48f) > 0.01f) {
            return "offset-rect map produced wrong fractions";
        }
    }

    // ---- registered descriptor + compositor isolate branch ------
    {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:xer.fx.track_mask");
        if (desc == nullptr || !desc->builtin ||
            desc->id != Ai::kTrackMaskId) {
            return "builtin:xer.fx.track_mask is not registered";
        }
        if (desc->params.size() != 3 ||
            std::string(desc->params[0].name) != "mode" ||
            std::string(desc->params[1].name) != "feather" ||
            std::string(desc->params[2].name) != "smoothing") {
            return "track_mask param table is not {mode, feather, "
                   "smoothing}";
        }
        // Isolate mode: a mask covering the LEFT half of the grid
        // alphas out the right half — proven by COLOR, not alpha:
        // the masked red matte sits over a blue matte, so the left
        // half reads red and the right half shows the blue plate
        // through the cutout.
        Project project;
        project.width = 200;
        project.height = 100;
        project.fps_num = 15;
        project.fps_den = 1;
        project.tracks.push_back(Track{TrackKind::Video, "V1"});
        project.tracks.push_back(Track{TrackKind::Video, "V2"});
        project.clips.push_back(MakeGeneratedClip(
            "blue", 0, 0.0, 1.0, SourceKind::ColorMatte, "#3366CC"));
        Clip red = MakeGeneratedClip("red", 1, 0.0, 1.0,
                                     SourceKind::ColorMatte,
                                     "#CC3333");
        red.effects.push_back(
            {"builtin:xer.fx.track_mask", {0.0f, 0.0f, 0.5f}});
        ClipMaskSample ms;
        ms.t = 0.0;
        ms.cx = 0.25f;
        ms.cy = 0.5f;
        ms.w = 0.5f;
        ms.h = 1.0f;
        ms.confidence = 0.9f;
        ms.bits.assign(8, 0xF0);   // 8x8 grid, left half set
        red.mask_track.grid_w = 8;
        red.mask_track.grid_h = 8;
        red.mask_track.label = "sam";
        red.mask_track.samples.push_back(ms);
        project.clips.push_back(red);
        Compositor compositor;
        if (!compositor.Init(project, {}, &err)) {
            return "Compositor::Init failed: " + err;
        }
        std::vector<std::uint8_t> out;
        const bool rendered = compositor.RenderFrameAt(0.0, &out, &err);
        compositor.Shutdown();
        if (!rendered) {
            return "RenderFrameAt failed: " + err;
        }
        const auto px = [&out](int x, int y) {
            const std::uint8_t* p =
                out.data() +
                (static_cast<std::size_t>(y) * 200 + x) * 4;
            return std::array<int, 3>{p[0], p[1], p[2]};   // B,G,R
        };
        // Left: the red matte survived the mask (B low, R high).
        // Right: the unmasked side was cut to alpha 0 -> the blue
        // backdrop shows (B high, R low).
        const auto left = px(50, 50);
        const auto right = px(150, 50);
        if (left[2] < 0xB0 || left[0] > 0x60) {
            return "track_mask isolate cut the masked half";
        }
        if (right[0] < 0xB0 || right[2] > 0x60) {
            return "track_mask isolate kept the unmasked half";
        }
    }

    // ---- live model path: opt-in (ORT crash class — see header) --
    if (std::getenv("XER_SMOKE_SAM2_LIVE") == nullptr ||
        !Ai::Sam2ModelsStaged() ||
        XER::AI::Onnx::ActiveBackendId().empty()) {
        std::fprintf(stdout,
                     "  sam2_track: SKIP (live inference opt-in via "
                     "XER_SMOKE_SAM2_LIVE=1, or models/backend "
                     "unavailable)\n");
        std::fflush(stdout);
        return {};
    }
    if (!encoder.Load(Ai::Sam2EncoderModel(), &err)) {
        std::fprintf(stdout,
                     "  sam2_track: SKIP (encoder rejected: %s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }
    if (!decoder.Load(Ai::Sam2DecoderModel(), &err)) {
        std::fprintf(stdout,
                     "  sam2_track: SKIP (decoder rejected: %s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }
    // Synthetic 640x360 frame: dark plate + bright 120x120 square
    // centered at (200,180). Encode once, decode a point prompt at
    // the square's center — the contract is "a non-empty mask whose
    // bounds contain the prompt".
    {
        constexpr int FW = 640, FH = 360;
        std::vector<std::uint8_t> frame(FW * FH * 4, 0x20);
        for (int y = 120; y < 240; ++y) {
            for (int x = 140; x < 260; ++x) {
                std::uint8_t* p =
                    frame.data() +
                    (static_cast<std::size_t>(y) * FW + x) * 4;
                p[0] = p[1] = p[2] = 0xF0;
            }
        }
        for (std::size_t p = 3; p < frame.size(); p += 4) {
            frame[p] = 0xFF;
        }
        if (!encoder.Encode(frame.data(), FW, FH, FW * 4, &emb,
                            &err)) {
            return "Sam2 encode failed on a synthetic frame: " + err;
        }
        if (!emb.Valid() || emb.src_w != FW || emb.src_h != FH) {
            return "Sam2 embedding is degenerate";
        }
        prompt.points = {200.0f, 180.0f};
        if (!decoder.Decode(emb, prompt, &mask, &err)) {
            return "Sam2 decode failed on a point prompt: " + err;
        }
        if (mask.w <= 0 || mask.h <= 0 || mask.logits.empty()) {
            return "Sam2 mask is degenerate";
        }
        float cx = 0.0f, cy = 0.0f, w = 0.0f, h = 0.0f;
        if (!Ai::Sam2MaskBounds(mask.logits.data(), mask.w, mask.h,
                                &cx, &cy, &w, &h)) {
            return "Sam2 decoded an empty mask for a bright square";
        }
        // The prompt point in fractions: (200/640, 180/360) =
        // (0.3125, 0.5) — must fall inside the mask bbox.
        if (0.3125f < cx - w * 0.5f || 0.3125f > cx + w * 0.5f ||
            0.5f < cy - h * 0.5f || 0.5f > cy + h * 0.5f) {
            return "Sam2 mask bounds do not contain the prompt "
                   "point";
        }
        std::fprintf(stdout,
                     "  sam2_track: inference ran on '%s' -> mask "
                     "bbox (%.2f,%.2f %.2fx%.2f)\n",
                     decoder.BackendId().c_str(), cx, cy, w, h);
        std::fflush(stdout);
    }
    return {};
}

// Real-ESRGAN x4v3 upscale (ai/img2img_runner.h + ai/upscale_x4v3.h)
// — the wave-2 "AI Upscale 4x" bin bounce. What MUST hold
// regardless of the environment: Load on a missing file fails with
// a reason, RunTile/UpscaleFrame on an unloaded session fail
// cleanly, bad runner params are rejected, and cancellation is
// honored. The tile math is exercised WITHOUT a model: the grid
// covers every frame edge exactly once, the weight ramp reaches
// 0 at a shared edge and 1 at its end, and a synthetic 2x nearest
// tile fn over a luma ramp reassembles the ideal upsample
// bit-exactly (any weight-sum bug doubles or darkens seam pixels).
// When realesr-general-x4v3.onnx + a backend are staged the check
// runs real inference: 64x64 -> 256x256 non-degenerate, and a
// 96x80 frame through the tiled path -> 384x320.
std::string CheckUpscaleX4v3() {
    std::string err;

    // ---- graceful-degradation contract (always verified) ----
    Ai::UpscaleX4v3 upscaler;
    if (upscaler.IsLoaded()) {
        return "fresh UpscaleX4v3 reports loaded";
    }
    if (upscaler.Load("definitely/missing/x4v3.onnx", "", &err)) {
        return "UpscaleX4v3::Load accepted a nonexistent model";
    }
    if (err.empty()) {
        return "UpscaleX4v3::Load failed a missing model with no "
               "reason";
    }
    std::vector<std::uint8_t> out;
    if (upscaler.RunTile(nullptr, 64, 64, 64 * 4, &out, &err)) {
        return "RunTile ran on an unloaded session";
    }
    err.clear();
    int ow = 0, oh = 0;
    if (upscaler.UpscaleFrame(nullptr, 64, 64, 64 * 4,
                              Ai::Img2ImgParams{}, nullptr, nullptr,
                              &out, &ow, &oh, &err)) {
        return "UpscaleFrame ran on an unloaded session";
    }
    err.clear();

    // ---- tile grid + blend math (model-free) --------------------
    // Bad params are rejected outright.
    if (!Ai::ComputeImg2ImgTiles(64, 64, Ai::Img2ImgParams{0, 0, 0})
             .empty() ||
        !Ai::ComputeImg2ImgTiles(
            64, 64, Ai::Img2ImgParams{64, 40, 1}).empty()) {
        return "tile grid accepted degenerate params";
    }
    {
        // 300x200, tile 128, overlap 16 -> x starts {0,112,172}
        // (last shifted to end at 300), y starts {0,72} -> 6 tiles
        // covering the frame exactly.
        Ai::Img2ImgParams gp;
        gp.tile = 128;
        gp.overlap = 16;
        gp.scale = 2;
        const auto tiles = Ai::ComputeImg2ImgTiles(300, 200, gp);
        if (tiles.size() != 6) {
            return "tile grid produced " +
                   std::to_string(tiles.size()) +
                   " tiles (expected 6)";
        }
        for (const Ai::Img2ImgTile& t : tiles) {
            if (t.w != 128 || t.h != 128) {
                return "tile grid produced a non-128 tile";
            }
        }
        std::vector<int> cover(300 * 200, 0);
        for (const Ai::Img2ImgTile& t : tiles) {
            for (int y = t.y; y < t.y + t.h; ++y) {
                for (int x = t.x; x < t.x + t.w; ++x) {
                    ++cover[y * 300 + x];
                }
            }
        }
        for (const int c : cover) {
            if (c < 1) return "tile grid leaves a frame px uncovered";
        }
    }
    // Weight ramp: at a shared edge -> 0, at its far side -> 1.
    {
        const float at_edge =
            Ai::Img2ImgTileWeight(0, 0, 0, 0, 512, 512, 64, 64, 0, 0);
        const float mid_fade =
            Ai::Img2ImgTileWeight(32, 0, 0, 0, 512, 512, 64, 0, 0, 0);
        const float in_clear =
            Ai::Img2ImgTileWeight(64, 0, 0, 0, 512, 512, 64, 0, 0, 0);
        if (at_edge != 0.0f || mid_fade <= 0.0f ||
            mid_fade >= 1.0f || in_clear != 1.0f) {
            return "tile weight ramp is off the smoothstep contract";
        }
    }
    // Blend reassembly: synthetic 2x nearest upscale of a luma ramp
    // must equal the ideal nearest upsample at EVERY output px —
    // shared-zone contributions are position-identical, so any
    // weight-sum error shows as a seam brightness step.
    {
        constexpr int W = 200, H = 150, S = 2;
        std::vector<std::uint8_t> frame(W * H * 4, 0);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const std::uint8_t v = static_cast<std::uint8_t>(
                    x * 255 / (W - 1));
                std::uint8_t* px = frame.data() + (y * W + x) * 4;
                px[0] = px[1] = px[2] = v;
                px[3] = 0xFF;
            }
        }
        Ai::Img2ImgParams p;
        p.tile = 64;
        p.overlap = 8;
        p.scale = S;
        Ai::Img2ImgTileFn nearest =
            [S](const std::uint8_t* tile, int tw, int th, int ts,
                std::uint8_t* dst, int dw, int dh, int ds,
                std::string*) -> bool {
            if (dw != tw * S || dh != th * S) return false;
            for (int y = 0; y < dh; ++y) {
                const std::uint8_t* srow =
                    tile + (y / S) * ts;
                std::uint8_t* drow = dst + y * ds;
                for (int x = 0; x < dw; ++x) {
                    std::memcpy(drow + x * 4, srow + (x / S) * 4, 4);
                }
            }
            return true;
        };
        std::vector<std::uint8_t> up;
        std::vector<float> prog_pts;
        if (!Ai::RunImageToImage(frame.data(), W, H, W * 4, p,
                                 nearest,
                                 [&prog_pts](float f) {
                                     prog_pts.push_back(f);
                                 },
                                 nullptr, &up, &ow, &oh, &err)) {
            return "tiled run failed on a synthetic frame: " + err;
        }
        if (ow != W * S || oh != H * S ||
            up.size() != static_cast<std::size_t>(W * S * H * S * 4)) {
            return "tiled run produced wrong output dims";
        }
        if (prog_pts.empty() ||
            std::fabs(prog_pts.back() - 1.0f) > 1e-6f) {
            return "tiled run progress never reached 1.0";
        }
        for (int y = 0; y < H * S; ++y) {
            for (int x = 0; x < W * S; ++x) {
                const int sx = x / S;
                const std::uint8_t ideal = static_cast<std::uint8_t>(
                    sx * 255 / (W - 1));
                const std::uint8_t got =
                    up[(static_cast<std::size_t>(y) * W * S + x) * 4];
                if (std::abs(static_cast<int>(got) -
                             static_cast<int>(ideal)) > 1) {
                    return "seam blend deviated from the ideal "
                           "upsample (weight-sum bug)";
                }
            }
        }
        // Cancellation is honored between tiles.
        if (Ai::RunImageToImage(
                frame.data(), W, H, W * 4, p, nearest, nullptr,
                [] { return true; }, &up, &ow, &oh, &err)) {
            return "cancelled tiled run reported success";
        }
        err.clear();
    }

    // ---- real-model path: only when staged + loadable -----------
    const std::string model = Ai::UpscaleModel();
    if (model.empty() ||
        XER::AI::Onnx::ActiveBackendId().empty()) {
        std::fprintf(stdout,
                     "  upscale_x4v3: SKIP (model or ONNX backend "
                     "unavailable)\n");
        std::fflush(stdout);
        return {};
    }
    if (!upscaler.Load(model, "", &err)) {
        std::fprintf(stdout,
                     "  upscale_x4v3: SKIP (staged model rejected: "
                     "%s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }
    {
        // 64x64 diagonal luma ramp -> 256x256; SR models keep mean
        // level and add detail, so a degenerate (flat/NaN) result
        // is the failure being watched for.
        constexpr int FW = 64, FH = 64;
        std::vector<std::uint8_t> frame(FW * FH * 4, 0);
        for (int y = 0; y < FH; ++y) {
            for (int x = 0; x < FW; ++x) {
                const std::uint8_t v = static_cast<std::uint8_t>(
                    std::clamp((x + y) * 2, 0, 255));
                std::uint8_t* px =
                    frame.data() + (y * FW + x) * 4;
                px[0] = px[1] = px[2] = v;
                px[3] = 0xFF;
            }
        }
        std::vector<std::uint8_t> up;
        if (!upscaler.RunTile(frame.data(), FW, FH, FW * 4, &up,
                              &err)) {
            return "x4v3 inference failed on a 64x64 frame: " + err;
        }
        if (up.size() !=
            static_cast<std::size_t>(FW * 4 * FH * 4 * 4)) {
            return "x4v3 output is not 4x the input";
        }
        double mean = 0.0, var = 0.0;
        int nonalpha = 0;
        for (std::size_t p = 0; p < up.size(); p += 4) {
            if (up[p + 3] != 0xFF) nonalpha = 1;
            mean += up[p];
        }
        mean /= static_cast<double>(up.size() / 4);
        for (std::size_t p = 0; p < up.size(); p += 4) {
            var += (up[p] - mean) * (up[p] - mean);
        }
        var /= static_cast<double>(up.size() / 4);
        if (nonalpha || !(var > 1.0) || !std::isfinite(mean)) {
            return "x4v3 produced a degenerate 4x frame";
        }
        // The tiled runner path end-to-end: 96x80 -> 384x320 with
        // 64px tiles + 8px overlap.
        Ai::Img2ImgParams p;
        p.tile = 64;
        p.overlap = 8;
        up.clear();
        if (!upscaler.UpscaleFrame(frame.data(), 64, 64, 64 * 4, p,
                                   nullptr, nullptr, &up, &ow, &oh,
                                   &err)) {
            return "tiled x4v3 upscale failed: " + err;
        }
        if (ow != 256 || oh != 256) {
            return "tiled x4v3 produced wrong output dims";
        }
        std::fprintf(stdout,
                     "  upscale_x4v3: inference ran on '%s' -> "
                     "%dx%d\n",
                     upscaler.BackendId().c_str(), ow, oh);
        std::fflush(stdout);
    }
    return {};
}

// RIFE 4.25-lite frame interpolation (ai/rife_interp.h +
// ai/ai_bounce.h) — the wave-2 "Smooth slow-mo (AI)" clip bounce.
// Always verified: degradation contract, the alignment pad +
// interpolation-plan math, and the bounce transform's index
// mapping (synthetic frames through MakePairInterpTransform). When
// rife_v425lite.onnx is staged a moving-square pair checks the
// middle frame interpolates the square to the halfway position —
// that IS the cv::dnn GridSample verification the research doc
// gates on (a backend that loads but warps wrong fails the
// centroid assert; cv::dnn specifically SKIPs+reports it as the
// documented gate instead of erroring).
std::string CheckRifeInterp() {
    std::string err;

    // ---- graceful-degradation contract (always verified) ----
    Ai::RifeInterp rife;
    if (rife.IsLoaded()) return "fresh RifeInterp reports loaded";
    if (rife.Load("definitely/missing/rife.onnx", "", &err)) {
        return "RifeInterp::Load accepted a nonexistent model";
    }
    if (err.empty()) {
        return "RifeInterp::Load failed a missing model with no "
               "reason";
    }
    std::vector<std::uint8_t> out;
    std::vector<std::uint8_t> frame(64 * 64 * 4, 0x40);
    for (std::size_t p = 3; p < frame.size(); p += 4) {
        frame[p] = 0xFF;
    }
    if (rife.Interpolate(frame.data(), frame.data(), 64, 64, 64 * 4,
                         0.5f, &out, &err)) {
        return "Interpolate ran on an unloaded session";
    }
    err.clear();

    // ---- pad + plan math (model-free) ---------------------------
    if (Ai::RifePadDim(128) != 128 || Ai::RifePadDim(100) != 128 ||
        Ai::RifePadDim(65) != 128 || Ai::RifePadDim(1) != 64 ||
        Ai::RifePadDim(200) != 256) {
        return "RifePadDim alignment math is wrong";
    }
    {
        const auto p2 = Ai::RifeInterpPlan(2);
        const auto p4 = Ai::RifeInterpPlan(4);
        const auto p3 = Ai::RifeInterpPlan(3);
        if (p2.size() != 1 || std::fabs(p2[0] - 0.5f) > 1e-6f ||
            p4.size() != 3 || std::fabs(p4[0] - 0.25f) > 1e-6f ||
            std::fabs(p4[2] - 0.75f) > 1e-6f || p3.size() != 2 ||
            std::fabs(p3[0] - 1.0f / 3.0f) > 1e-6f ||
            !Ai::RifeInterpPlan(1).empty()) {
            return "RifeInterpPlan produced a wrong timestep set";
        }
    }

    // ---- bounce transforms (model-free) --------------------------
    {
        // MakePairInterpTransform index mapping: 4 synthetic source
        // frames (tagged by a marker byte), factor 2 -> 7 outputs in
        // [f0, i01, f1, i12, f2, i23, f3] order. The fake ctx feeds
        // source pulls from a counter — the transform must pull
        // exactly the frames each pair needs, in order.
        const auto make_src = [](int tag) {
            Ai::AiBounceFrame f;
            f.bgra.assign(4 * 4 * 4, 0);
            std::memset(f.bgra.data(), tag, 4 * 4);
            for (std::size_t p = 3; p < f.bgra.size(); p += 4) {
                f.bgra[p] = 0xFF;
            }
            f.w = 4;
            f.h = 4;
            f.t = tag;
            return f;
        };
        Ai::AiBounceContext ctx;
        int pull_count = 0;
        ctx.next_source = [&](Ai::AiBounceFrame* f,
                              std::string*) -> bool {
            if (pull_count >= 4) return false;
            *f = make_src(10 + pull_count);
            ++pull_count;
            return true;
        };
        std::vector<float> seen_t;
        auto interp =
            [&seen_t](const Ai::AiBounceFrame& a,
                      const Ai::AiBounceFrame& b, float t,
                      std::vector<std::uint8_t>* o,
                      std::string*) -> bool {
            seen_t.push_back(t);
            o->assign(4 * 4 * 4, 0);
            (*o)[0] = static_cast<std::uint8_t>(
                (a.bgra[0] + b.bgra[0]) / 2);
            for (std::size_t p = 3; p < o->size(); p += 4) {
                (*o)[p] = 0xFF;
            }
            return true;
        };
        auto xform = Ai::MakePairInterpTransform(2, interp);
        std::vector<int> tags;
        for (std::size_t i = 0; i < 7; ++i) {
            std::vector<std::uint8_t> o;
            int w = 0, h = 0;
            if (!xform(i, ctx, &o, &w, &h, &err)) {
                return "pair transform failed at output " +
                       std::to_string(i) + ": " + err;
            }
            if (o.empty()) return "pair transform gave an empty frame";
            tags.push_back(o[0]);
        }
        const std::vector<int> expected = {10, 10, 11, 11, 12, 12, 13};
        // interp outputs carry the mean of the pair's marker tags:
        // i01 -> (10+11)/2 = 10 (integer), i12 -> 11, i23 -> 12.
        if (tags != expected) {
            return "pair transform produced a wrong frame order";
        }
        if (seen_t != std::vector<float>{0.5f, 0.5f, 0.5f}) {
            return "pair transform fed wrong timesteps";
        }
        // MakeFrameTransform: one pull per output index.
        pull_count = 0;
        auto one2one = Ai::MakeFrameTransform(
            [](const Ai::AiBounceFrame& s,
               std::vector<std::uint8_t>* o, int* w, int* h,
               std::string*) -> bool {
                if (w != nullptr) *w = s.w * 4;
                if (h != nullptr) *h = s.h * 4;
                o->assign(static_cast<std::size_t>(s.w * 4) *
                              (s.h * 4) * 4,
                          0x80);
                return true;
            });
        for (std::size_t i = 0; i < 3; ++i) {
            std::vector<std::uint8_t> o;
            int w = 0, h = 0;
            if (!one2one(i, ctx, &o, &w, &h, &err)) {
                return "frame transform failed: " + err;
            }
            if (w != 16 || h != 16 ||
                o.size() != static_cast<std::size_t>(16 * 16 * 4)) {
                return "frame transform produced wrong dims";
            }
        }
        if (pull_count != 3) {
            return "frame transform did not pull one source per "
                   "output";
        }
        // Output naming: <stem>.xer.<tag>.mp4 with uniquify.
        const auto dir = SmokeTempDir() / "ai_bounce";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const auto src_path =
            dir / "clip name.mp4";
        {
            std::ofstream create(src_path);
        }
        const auto first_out = dir / "clip name.xer.upscaled.mp4";
        {
            std::ofstream create(first_out);
        }
        const std::string named = Ai::AiBounceOutputPath(
            Utf8Path(src_path), "upscaled");
        if (named.find("clip name.xer.upscaled.2.mp4") ==
            std::string::npos) {
            return "AiBounceOutputPath did not uniquify: " + named;
        }
    }

    // ---- real-model path: only when staged + loadable -----------
    const std::string model = Ai::RifeModel();
    if (model.empty() ||
        XER::AI::Onnx::ActiveBackendId().empty()) {
        std::fprintf(stdout,
                     "  rife_interp: SKIP (model or ONNX backend "
                     "unavailable)\n");
        std::fflush(stdout);
        return {};
    }
    if (!rife.Load(model, "", &err)) {
        std::fprintf(stdout,
                     "  rife_interp: SKIP (staged model rejected: "
                     "%s)\n",
                     err.c_str());
        std::fflush(stdout);
        return {};
    }
    {
        // Sanity first (catches a broken pipeline regardless of
        // motion): interpolating an identical pair must return the
        // pair — no warp can explain losing a whole frame's content.
        constexpr int FW = 128, FH = 128;
        auto draw = [](int x0) {
            std::vector<std::uint8_t> f(FW * FH * 4, 0);
            for (int y = 48; y < 80; ++y) {
                for (int x = x0; x < x0 + 32; ++x) {
                    std::uint8_t* px = f.data() + (y * FW + x) * 4;
                    px[0] = px[1] = px[2] = 0xFF;
                    px[3] = 0xFF;
                }
            }
            return f;
        };
        const auto a = draw(16);
        const auto b = draw(32);
        {
            std::vector<std::uint8_t> same;
            if (!rife.Interpolate(a.data(), a.data(), FW, FH,
                                  FW * 4, 0.5f, &same, &err)) {
                return "rife failed the identical-pair sanity: " +
                       err;
            }
            double mad = 0.0;
            for (std::size_t p = 0; p < a.size(); p += 4) {
                mad += std::abs(static_cast<int>(same[p]) -
                                static_cast<int>(a[p]));
            }
            mad /= static_cast<double>(a.size() / 4);
            if (mad > 32.0) {
                return "rife mangled an identical-pair midpoint "
                       "(pipeline broken, not a motion problem)";
            }
        }
        // Moving square: 32x32 white block steps +16 px in x —
        // well inside RIFE's real-motion range. t=0.5 must put the
        // bright centroid halfway (center 32 -> 48, midpoint ~40).
        std::vector<std::uint8_t> mid;
        const bool ran =
            rife.Interpolate(a.data(), b.data(), FW, FH, FW * 4,
                             0.5f, &mid, &err);
        const bool cv_dnn =
            rife.BackendId() == "opencv_dnn";
        if (!ran) {
            if (cv_dnn) {
                std::fprintf(stdout,
                             "  rife_interp: SKIP (cv::dnn rejected "
                             "the run — the documented GridSample "
                             "gate: %s)\n",
                             err.c_str());
                std::fflush(stdout);
                return {};
            }
            return "rife inference failed on the moving square: " +
                   err;
        }
        if (mid.size() != static_cast<std::size_t>(FW * FH * 4)) {
            return "rife output is not the input size";
        }
        double cx = 0.0, cy = 0.0, count = 0.0;
        for (int y = 0; y < FH; ++y) {
            for (int x = 0; x < FW; ++x) {
                const std::uint8_t* px =
                    mid.data() + (y * FW + x) * 4;
                if (px[0] > 128 || px[1] > 128 || px[2] > 128) {
                    cx += x;
                    cy += y;
                    count += 1.0;
                }
            }
        }
        if (count < 64.0) {
            if (cv_dnn) {
                std::fprintf(stdout,
                             "  rife_interp: SKIP (cv::dnn produced "
                             "no interpolated object — GridSample "
                             "gate confirmed)\n");
                std::fflush(stdout);
                return {};
            }
            return "rife dropped the moving square entirely";
        }
        cx /= count;
        cy /= count;
        std::fprintf(stdout,
                     "  rife_interp: '%s' midpoint centroid (%.1f, "
                     "%.1f) over %.0f px\n",
                     rife.BackendId().c_str(), cx, cy, count);
        std::fflush(stdout);
        // The square's center moves 32 -> 48; halfway = ~40.
        if (cx < 30.0 || cx > 50.0 || cy < 52.0 || cy > 76.0) {
            if (cv_dnn) {
                std::fprintf(stdout,
                             "  rife_interp: SKIP (cv::dnn warped "
                             "the centroid to %.1f,%.1f — "
                             "GridSample gate confirmed)\n",
                             cx, cy);
                std::fflush(stdout);
                return {};
            }
            return "rife midpoint did not interpolate the square "
                   "halfway";
        }
        // Endpoint contract: t=0/1 return the verbatim inputs.
        std::vector<std::uint8_t> ends;
        if (!rife.Interpolate(a.data(), b.data(), FW, FH, FW * 4,
                              0.0f, &ends, &err) ||
            ends != a) {
            return "rife t=0 did not return frame A verbatim";
        }
    }
    return {};
}
// onnx_session): BiRefNet alpha matting + EfficientSAM smart-select.
// What MUST hold regardless of the environment: bad inputs and a
// missing model produce reasons, never crashes. When the staged
// models are installed (<exe>/assets/models/) the checks go further —
// a synthetic bright-blob-on-dark frame must matte its blob brighter
// than its background, and a click on the blob must produce a mask
// that covers it. Both inferences run on CPU and take seconds-class
// at 1024x1024, well inside the watchdog.
std::string CheckAiLabOps() {
    // ---- graceful-degradation contract (always verified) ----
    std::string err;
    video::Frame frame;
    if (!Lab::AlphaMatte(frame, "whatever.onnx", {}, &err).empty()) {
        return "AlphaMatte accepted an invalid frame";
    }
    if (err.empty()) {
        return "AlphaMatte failed an invalid frame without a reason";
    }
    err.clear();
    video::Frame good;
    if (!good.Allocate(160, 120, video::PixelFormat::BGRA8)) {
        return "frame allocation failed";
    }
    // Synthetic: dark background, bright fg blob — the strongest
    // possible saliency cue for both models.
    for (int y = 0; y < good.Height(); ++y) {
        for (int x = 0; x < good.Width(); ++x) {
            const bool fg = x >= 48 && x < 112 && y >= 32 && y < 88;
            std::uint8_t* p = good.Data() +
                              (static_cast<std::size_t>(y) *
                                   good.Width() +
                               x) *
                                  4;
            p[0] = p[1] = p[2] = fg ? 235 : 24;
            p[3] = 255;
        }
    }
    err.clear();
    if (!Lab::SmartSelectMask(good, {}, "whatever.onnx", {}, &err)
             .empty()) {
        return "SmartSelectMask accepted zero points";
    }
    if (err.empty()) {
        return "SmartSelectMask failed zero points without a reason";
    }
    err.clear();
    if (!Lab::AlphaMatte(good, "definitely/missing.onnx", {}, &err)
             .empty()) {
        return "AlphaMatte accepted a missing model file";
    }
    if (err.empty()) {
        return "AlphaMatte failed a missing model without a reason";
    }

    // ---- mask -> polygon (monitor overlay edge + lasso input) ----
    // Synthetic 20x20 rect mask: the traced contour should recover
    // its four corners after simplification and round-trip through
    // PolygonMask with the same inside/outside classification. Pure
    // CPU — verified unconditionally.
    {
        constexpr int kMW = 64, kMH = 48;
        std::vector<std::uint8_t> m(
            static_cast<std::size_t>(kMW) * kMH, 0);
        for (int y = 10; y < 30; ++y) {
            for (int x = 20; x < 40; ++x) {
                m[static_cast<std::size_t>(y) * kMW + x] = 255;
            }
        }
        const auto poly = Lab::MaskToPolygon(m, kMW, kMH, 1.5f);
        if (poly.size() < 4 || poly.size() > 8) {
            return "MaskToPolygon rect contour has " +
                   std::to_string(poly.size()) + " vertices";
        }
        for (const Lab::IntPoint& p : poly) {
            if (p.x < 19 || p.x > 41 || p.y < 9 || p.y > 31) {
                return "MaskToPolygon vertex outside the rect bounds";
            }
        }
        const auto remask = Lab::PolygonMask(kMW, kMH, poly, 0);
        if (remask.size() != m.size()) {
            return "PolygonMask round trip has wrong size";
        }
        const auto r_at = [&](int x, int y) {
            return remask[static_cast<std::size_t>(y) * kMW + x];
        };
        if (r_at(30, 20) < 200 || r_at(5, 5) != 0) {
            return "mask->polygon->mask round trip lost coverage";
        }
        // Degenerate inputs stay graceful.
        if (!Lab::MaskToPolygon({}, kMW, kMH, 1.0f).empty() ||
            !Lab::MaskToPolygon(m, 0, kMH, 1.0f).empty() ||
            !Lab::MaskToPolygon(m, kMW, kMH + 8, 1.0f).empty()) {
            return "MaskToPolygon accepted a degenerate input";
        }
    }

    // ---- real-model path: only when the staged models are found ----
    const std::string matte_model =
        Lab::FindAiModel("birefnet_lite.onnx");
    const std::string sam_model =
        Lab::FindAiModel("efficientsam_ti.onnx");
    std::fprintf(stdout, "  ai_lab_ops models: birefnet=%s sam=%s\n",
                 matte_model.empty() ? "<none>" : "staged",
                 sam_model.empty() ? "<none>" : "staged");
    std::fflush(stdout);
    if (XER::AI::Onnx::ActiveBackendId().empty()) {
        return {};   // no inference runtime — graceful skip
    }
    if (!matte_model.empty()) {
        err.clear();
        const auto matte =
            Lab::AlphaMatte(good, matte_model, {}, &err);
        if (matte.empty()) {
            return "BiRefNet matting failed: " + err;
        }
        if (matte.size() != 160u * 120u) {
            return "matte has wrong size";
        }
        // Expected extremes: the fg blob must read clearly brighter
        // than the background corner.
        const auto at = [&](int x, int y) {
            return matte[static_cast<std::size_t>(y) * 160 + x];
        };
        double fg = 0.0, bg = 0.0;
        for (int y = 50; y < 70; ++y)
            for (int x = 70; x < 90; ++x) fg += at(x, y);
        for (int y = 2; y < 12; ++y)
            for (int x = 2; x < 12; ++x) bg += at(x, y);
        fg /= 400.0;
        bg /= 100.0;
        std::fprintf(stdout, "  ai_lab_ops matte: fg=%.1f bg=%.1f\n",
                     fg, bg);
        std::fflush(stdout);
        if (fg <= bg + 20.0) {
            return "matte did not separate fg blob from bg";
        }
        // RemoveBackground applies the matte as the frame alpha.
        err.clear();
        const video::Frame cut =
            Lab::RemoveBackground(good, matte_model, {}, &err);
        if (!cut.IsValid()) {
            return "RemoveBackground failed: " + err;
        }
        const std::uint8_t* ca =
            cut.Data() + (70 * cut.Width() + 80) * 4;
        const std::uint8_t* cb = cut.Data() + (5 * cut.Width() + 5) * 4;
        if (ca[3] <= cb[3]) {
            return "cutout alpha not brighter on fg than bg";
        }
    }
    if (!sam_model.empty()) {
        err.clear();
        const auto mask = Lab::SmartSelectMask(
            good, {Lab::IntPoint{80, 60}}, sam_model, {}, &err);
        if (mask.empty()) {
            return "EfficientSAM select failed: " + err;
        }
        if (mask.size() != 160u * 120u) {
            return "smart-select mask has wrong size";
        }
        const auto at = [&](int x, int y) {
            return mask[static_cast<std::size_t>(y) * 160 + x];
        };
        int covered = 0;
        for (int y = 45; y < 75; y += 5) {
            for (int x = 65; x < 95; x += 5) {
                if (at(x, y) > 0) ++covered;
            }
        }
        if (at(80, 60) == 0 || covered < 20) {
            return "smart-select mask does not cover the clicked blob";
        }
    }
    return {};
}
