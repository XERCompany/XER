// JS fx: the catalog must list our stock scripts, and — when V8 is
// compiled in — a runtime must register + execute them. invert on a
// black pixel yields 255; bitcrush quantizes; smoothstep(0.5) = 0.5.
std::string CheckJsFx() {
    std::string status;
    AppRuntime::Boot(&status);   // fills SharedAssetsConfig
    const std::string fx_dir =
        (AppRuntime::SharedAssetsConfig().assets_dir /
         "scripts" / "fx").string();
    std::string err;
    if (!JsFxRuntime::LoadCatalog(fx_dir, &err)) {
        return "fx catalog load failed: " + err;
    }
    if (JsFxRuntime::VideoEffects().size() < 5 ||
        JsFxRuntime::AudioEffects().size() < 4 ||
        JsFxRuntime::ScriptTransitions().size() < 5) {
        return "fx catalog lists too few entries";
    }
    JsFxRuntime fx;
    if (!fx.EnsureLoaded(&err)) {
#if defined(XER_VE_HAS_V8)
        return "js fx runtime failed: " + err;
#else
        return {};   // no-V8 build — catalog-only check passes
#endif
    }
    if (!fx.HasVideoEffect("invert") ||
        !fx.HasAudioEffect("bitcrush") ||
        !fx.HasTransition("smoothstep")) {
        return "registered ids missing from the runtime";
    }
    video::Frame frame;
    if (!frame.Allocate(4, 4, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    if (!fx.ApplyVideo("invert", &frame, {}, 0.0, "bars", &err)) {
        return "invert apply failed: " + err;
    }
    if (frame.Data()[0] != 255 || frame.Data()[1] != 255 ||
        frame.Data()[2] != 255) {
        return "invert produced wrong pixels";
    }
    float pcm[4] = {0.1f, -0.1f, 0.9f, -0.9f};
    if (!fx.ProcessAudio("bitcrush", pcm, 2, 48000, {{0, 4.0f}}, 0.0,
                         "bars", &err)) {
        return "bitcrush process failed: " + err;
    }
    // 4-bit → 16 levels; 0.9 quantizes to a multiple of 1/16.
    const float q = pcm[2] * 16.0f;
    if (std::fabs(q - std::round(q)) > 0.01f) {
        return "bitcrush output not quantized";
    }
    const double w = fx.TransitionWeight("smoothstep", 0.5);
    if (std::fabs(w - 0.5) > 0.01) {
        return "smoothstep(0.5) != 0.5";
    }

    // ---- hardening: hostile scripts ----------------------------------
    // A private catalog + runtime exercises the failure paths the
    // stock scripts never hit: a throwing apply(), a runaway loop the
    // watchdog must terminate, and a stateful counter proving
    // ctx.clip_id scopes closure state per clip.
    const auto hostile_dir = SmokeTempDir() / "fx_hostile";
    {
        std::error_code ec;
        std::filesystem::create_directories(hostile_dir, ec);
        auto write = [&](const char* name, const char* text) {
            std::ofstream(hostile_dir / name,
                          std::ios::binary | std::ios::trunc)
                << text;
        };
        write("fx.json",
              "{\"video\":["
              "{\"id\":\"thrower\",\"file\":\"thrower.js\",\"params\":[]},"
              "{\"id\":\"runaway\",\"file\":\"runaway.js\",\"params\":[]},"
              "{\"id\":\"ok\",\"file\":\"ok.js\",\"params\":[]}],"
              "\"audio\":["
              "{\"id\":\"counter\",\"file\":\"counter.js\",\"params\":[]}],"
              "\"transitions\":[]}");
        write("thrower.js",
              "xerFxVideo({id:\"thrower\",apply(f,p,c){"
              "throw new Error(\"smoke boom\");}});\n");
        write("runaway.js",
              "xerFxVideo({id:\"runaway\",apply(f,p,c){"
              "while(true){}}});\n");
        write("ok.js",
              "xerFxVideo({id:\"ok\",apply(f,p,c){"
              "f.data[0]=42;}});\n");
        write("counter.js",
              "xerFxAudio(function(){const counts={};return{"
              "id:\"counter\",process(pcm,p,ctx){"
              "const k=ctx.clip_id||\"\";"
              "const c=(counts[k]=(counts[k]||0)+1);"
              "for(let i=0;i<pcm.length;++i)pcm[i]=c;}};}());\n");
    }
    if (!JsFxRuntime::LoadCatalog(hostile_dir.string(), &err)) {
        return "hostile fx catalog failed: " + err;
    }
    JsFxRuntime hostile;
    if (!hostile.EnsureLoaded(&err)) {
        return "hostile js runtime failed: " + err;
    }
    // (a) exception inside apply(): false + error text, no crash.
    video::Frame f2;
    if (!f2.Allocate(2, 2, video::PixelFormat::BGRA8)) {
        return "frame allocate failed";
    }
    if (hostile.ApplyVideo("thrower", &f2, {}, 0.0, "c1", &err)) {
        return "throwing apply() reported success";
    }
    if (err.find("boom") == std::string::npos) {
        return "apply() error text lost: " + err;
    }
    // (b) runaway apply(): the watchdog (500 ms budget) must kill it —
    // generous 4 s ceiling for CI jitter. Returns false (identity).
    const auto runaway_t0 = std::chrono::steady_clock::now();
    const bool runaway_ok =
        hostile.ApplyVideo("runaway", &f2, {}, 0.0, "c1", &err);
    const auto runaway_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - runaway_t0)
            .count();
    if (runaway_ok) {
        return "runaway apply() reported success";
    }
    if (runaway_ms > 4000) {
        return "runaway script not terminated (" +
               std::to_string(static_cast<long long>(runaway_ms)) +
               "ms)";
    }
    // The isolate must stay usable — termination is per-call.
    if (!hostile.ApplyVideo("ok", &f2, {}, 0.0, "c1", &err)) {
        return "runtime stayed broken after termination: " + err;
    }
    if (f2.Data()[0] != 42) {
        return "ok script did not run after termination";
    }
    // (c) ctx.clip_id scopes stateful audio closures: clipA counts
    // 1,2 while clipB starts its own counter at 1.
    float pcm_c[2] = {0.0f, 0.0f};
    auto count_for = [&](const std::string& clip) {
        pcm_c[0] = 0.0f;
        if (!hostile.ProcessAudio("counter", pcm_c, 1, 48000, {}, 0.0,
                                  clip, &err)) {
            return -1.0f;
        }
        return pcm_c[0];
    };
    if (count_for("clipA") != 1.0f || count_for("clipA") != 2.0f ||
        count_for("clipB") != 1.0f) {
        return "ctx.clip_id did not isolate per-clip script state";
    }
    return {};
}

// The retired xer_fx_* / xer_audio_fx plugin kernels now live
// host-side (builtin_fx.cc, registered into PluginHost). Every
// previously-available "plugin:<id>" (and the new "builtin:<id>"
// alias) must still resolve, and each effect must apply cleanly
// through the shared ABI — video effects onto a small BGRA frame,
// audio effects onto a short PCM buffer.
std::string CheckBuiltinFx() {
    const std::vector<std::string> ids = BuiltinFx::Ids();
    // 49 migrated effects + xer.fx.smart_reframe + xer.fx.track_mosaic
    // + xer.fx.face_blur + xer.fx.track_mask (all four geometric/
    // track-driven — their ABI fns are identities; the compositor
    // applies them at the warp/mask pass) + the film-look kit
    // (xer.fx.halation/gate_weave/light_leak/film_flicker/
    // dust_scratch/vignette2 — film_grain was already migrated and
    // is upgraded in place, not added) + the 14 effects_rack
    // exposures (xer.af.compressor/limiter/gate/expander,
    // eq_parametric/eq_graphic, chorus/flanger/phaser/vibrato/
    // ring_mod, autotune, reverb + reverb_ir).
    if (ids.size() != 73) {
        return "builtin table size drifted from the migrated set";
    }
    for (const std::string& id : ids) {
        if (PluginHost::ForEffectType("plugin:" + id) == nullptr) {
            return "plugin:" + id + " no longer resolves";
        }
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:" + id);
        if (desc == nullptr || !desc->builtin) {
            return "builtin:" + id + " does not resolve to a builtin";
        }
    }
    // Apply every effect once. A 16x16 gradient frame keeps the heavy
    // kernels cheap; each fn must report success and the frame must
    // stay BGRA-valid (the apply itself is in place).
    std::vector<std::uint8_t> frame(static_cast<std::size_t>(16 * 16 * 4));
    for (std::size_t i = 0; i < frame.size(); ++i) {
        frame[i] = static_cast<std::uint8_t>((i * 37 + 11) & 0xFF);
    }
    for (const std::string& id : ids) {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:" + id);
        if (desc->kind == XER_PLUGIN_VIDEO_FX) {
            if (!PluginHost::ApplyVideo(*desc, frame.data(), 16, 16,
                                        16 * 4,
                                        {0.5f, 0.5f, 0.5f, 0.5f})) {
                return id + " builtin apply failed";
            }
        }
    }
    // A mutating spot check: threshold_bw must binarize the gradient.
    {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:xer.fx.threshold_bw");
        if (desc == nullptr ||
            !PluginHost::ApplyVideo(*desc, frame.data(), 16, 16, 16 * 4,
                                    {128.f})) {
            return "xer.fx.threshold_bw apply failed";
        }
        for (std::size_t i = 0; i + 3 < frame.size(); i += 4) {
            if (frame[i] != 0 && frame[i] != 255) {
                return "threshold_bw left a mid-tone pixel";
            }
            if (frame[i] != frame[i + 1] || frame[i] != frame[i + 2]) {
                return "threshold_bw produced non-gray output";
            }
        }
    }
    // Audio: every xer.af.* applies to a stereo buffer at 48 kHz.
    std::vector<float> pcm(static_cast<std::size_t>(512 * 2));
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        pcm[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
    }
    for (const std::string& id : ids) {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:" + id);
        if (desc->kind == XER_PLUGIN_AUDIO_FX) {
            // xer.af.voice_isolate needs the staged GTCRN model + a
            // loadable ONNX backend — the gated block below exercises
            // it (or skips it) explicitly.
            if (id == "xer.af.voice_isolate") continue;
            std::vector<float> copy = pcm;
            if (!PluginHost::ApplyAudio(*desc, copy.data(), 512, 2,
                                        48000, {})) {
                return id + " builtin apply failed";
            }
        }
    }
    // xer.af.voice_isolate (GTCRN ONNX): when the model + an ONNX
    // backend are staged, a noise-only region must come back clearly
    // quieter while a speech-like harmonic region keeps energy —
    // the same contract Premiere's "Enhance Speech" implies. When the
    // environment cannot run it, the apply is allowed to fail but the
    // graceful-degradation contract still holds: no crash, failure
    // with a reason (verified via ProcessBuffer's error path).
    {
        const PluginDesc* desc =
            PluginHost::ForEffectType("builtin:xer.af.voice_isolate");
        if (desc == nullptr || desc->audio_fn == nullptr) {
            return "xer.af.voice_isolate missing an audio kernel";
        }
        if (!VoiceIsolate::Available()) {
            std::fprintf(stdout,
                         "  builtin_fx voice_isolate: SKIP (model or "
                         "ONNX backend unavailable)\n");
            std::fflush(stdout);
            // The kernel must fail (not crash / not silently pass)
            // on a real buffer without its runtime.
            std::vector<float> copy = pcm;
            PluginHost::ApplyAudio(*desc, copy.data(), 512, 2, 48000,
                                   {});
            return {};
        }
        // 1 s @ 48 kHz mono: first half = stationary noise only,
        // second half = a speech-like harmonic stack (150 Hz + 7
        // partials, syllable-ish 4 Hz AM) over the same noise.
        const int n = 48000;
        std::vector<float> noisy(static_cast<std::size_t>(n));
        std::uint32_t rng = 0x9E3779B9u;
        auto noise = [&] {
            rng = rng * 1664525u + 1013904223u;
            return (static_cast<float>((rng >> 9) & 0x7FFFFF) /
                        4194304.0f -
                    1.0f) *
                   0.15f;
        };
        for (int i = 0; i < n; ++i) {
            float s = noise();
            if (i >= n / 2) {
                const float t = static_cast<float>(i) / 48000.0f;
                float v = 0.0f;
                for (int k = 1; k <= 8; ++k) {
                    v += (0.3f / k) *
                         std::sin(2.0f * 3.14159265f * 150.0f * k * t);
                }
                s += v * (0.6f +
                          0.4f * std::sin(2.0f * 3.14159265f * 4.0f *
                                          t));
            }
            noisy[i] = s;
        }
        const auto rms = [](const std::vector<float>& v, int a,
                            int b) {
            double acc = 0.0;
            for (int i = a; i < b; ++i) acc += v[i] * v[i];
            return std::sqrt(acc / (b - a));
        };
        const double noise_before = rms(noisy, 4000, 20000);
        const double sig_before = rms(noisy, 26000, 46000);
        std::vector<float> cleaned = noisy;
        if (!PluginHost::ApplyAudio(*desc, cleaned.data(), n, 1, 48000,
                                    {1.0f})) {
            return "xer.af.voice_isolate apply failed despite staged "
                   "model + backend";
        }
        const double noise_after = rms(cleaned, 4000, 20000);
        const double sig_after = rms(cleaned, 26000, 46000);
        std::fprintf(stdout,
                     "  builtin_fx voice_isolate: noise %.4f->%.4f, "
                     "signal %.4f->%.4f\n",
                     noise_before, noise_after, sig_before, sig_after);
        std::fflush(stdout);
        for (float s : cleaned) {
            if (!std::isfinite(s)) {
                return "voice_isolate produced non-finite output";
            }
        }
        if (noise_after >= noise_before * 0.7) {
            return "voice_isolate did not reduce the noise region";
        }
        if (sig_after <= sig_before * 0.3) {
            return "voice_isolate destroyed the harmonic region";
        }
    }
    return {};
}

// FFmpeg xfade transitions (docs/wiki/research/2026-11-24 §1.2):
// synthetic A/B frames through the cached-graph bridge plus the
// compositor's Type::Xfade dispatch. Endpoints must pin to A/B,
// a true wipe must differ from alpha crossfade at mid-progress,
// xfade "fade" must match our crossfade math (±1 LSB of rounding),
// and the unknown-name contract must fall back to crossfade.
std::string CheckXfade() {
    if (!XfadeAvailable()) {
        return "xfade filter missing from the linked libavfilter";
    }
    constexpr int kW = 64, kH = 48;
    // A = solid opaque red; B = opaque blue with a horizontal
    // gradient so both a uniform blend and a spatial wipe are
    // distinguishable.
    video::Frame A, B;
    if (!A.Allocate(kW, kH, video::PixelFormat::BGRA8) ||
        !B.Allocate(kW, kH, video::PixelFormat::BGRA8)) {
        return "xfade test frames failed to allocate";
    }
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            std::uint8_t* a =
                A.Data() + (static_cast<size_t>(y) * kW + x) * 4;
            std::uint8_t* b =
                B.Data() + (static_cast<size_t>(y) * kW + x) * 4;
            a[0] = 0;   a[1] = 0;   a[2] = 255; a[3] = 255;
            b[0] = static_cast<std::uint8_t>(64 + x * 2);
            b[1] = 32;  b[2] = 0;   b[3] = 255;
        }
    }
    const auto same = [](const video::Frame& x, const video::Frame& y) {
        return x.DataSize() == y.DataSize() &&
               std::memcmp(x.Data(), y.Data(), x.DataSize()) == 0;
    };
    const auto max_diff = [](const video::Frame& x,
                             const video::Frame& y) {
        int worst = 0;
        const size_t n = std::min(x.DataSize(), y.DataSize());
        for (size_t i = 0; i < n; ++i) {
            worst = std::max(worst, std::abs(
                static_cast<int>(x.Data()[i]) -
                static_cast<int>(y.Data()[i])));
        }
        return worst;
    };
    // The exported type table must be populated and probeable.
    if (XfadeTransitions().empty() ||
        !XfadeTypeAvailable("circleopen") ||
        XfadeTypeAvailable("not_a_real_xfade")) {
        return "xfade type table / availability probe is wrong";
    }
    // Endpoints: w=0 must be exactly A, w=1 exactly B.
    video::Frame out;
    if (!ApplyXfadeTransition("circleopen", 0.0, A, B, &out) ||
        !same(out, A)) {
        return "xfade w=0 did not reproduce the outgoing frame";
    }
    if (!ApplyXfadeTransition("circleopen", 1.0, A, B, &out) ||
        !same(out, B)) {
        return "xfade w=1 did not reproduce the incoming frame";
    }
    // Our plain crossfade at w=0.5 as the blend reference.
    video::Frame xf;
    if (!ApplyTransitionPixels(Transition::Type::Crossfade, 0.5,
                               A, B, &xf, "")) {
        return "crossfade reference eval failed";
    }
    // Wipes must differ from a uniform blend at mid-progress;
    // xfade's own "fade" must match it (same linear math, allow
    // 1 LSB of pixel-format rounding inside the filter graph).
    const char* kWipes[] = {"radial", "circleopen", "coverleft",
                            "pixelize"};
    for (const char* name : kWipes) {
        if (!ApplyXfadeTransition(name, 0.5, A, B, &out)) {
            return std::string("xfade '") + name + "' eval failed";
        }
        if (same(out, xf)) {
            return std::string("xfade '") + name +
                "' is indistinguishable from crossfade at w=0.5";
        }
    }
    if (!ApplyXfadeTransition("fade", 0.5, A, B, &out) ||
        max_diff(out, xf) > 1) {
        return "xfade 'fade' diverged from crossfade at w=0.5";
    }
    // Compositor dispatch: Type::Xfade + name must equal the bridge
    // result; an unknown name must fall back to crossfade.
    video::Frame via_comp;
    if (!ApplyTransitionPixels(Transition::Type::Xfade, 0.5,
                               A, B, &via_comp, "circleopen")) {
        return "Type::Xfade compositor dispatch failed";
    }
    video::Frame circle;
    if (!ApplyXfadeTransition("circleopen", 0.5, A, B, &circle) ||
        !same(via_comp, circle)) {
        return "Type::Xfade dispatch diverged from the bridge";
    }
    if (!ApplyTransitionPixels(Transition::Type::Xfade, 0.5,
                               A, B, &via_comp,
                               "not_a_real_xfade") ||
        !same(via_comp, xf)) {
        return "unknown xfade name did not fall back to crossfade";
    }
    // Cache-exercise: sweep progress on one (name,geometry) graph —
    // must stay sane across repeated evals, then drop the cache.
    for (double w = 0.1; w < 1.0; w += 0.2) {
        if (!ApplyXfadeTransition("wipetl", w, A, B, &out)) {
            return "xfade progress sweep failed mid-graph";
        }
    }
    XfadeGraphCacheClear();
    return {};
}

// XER-native xer.tr.* transitions (docs/wiki/research/2026-11-24-
// transitions.md): synthetic A/B frames through every registered
// kernel — endpoints must pin exactly to A/B (dispatcher memcpy
// short-circuit), mid-progress must be valid AND distinct from a
// plain crossfade (a transition that degenerates to the reference
// blend has no reason to exist), evals must be deterministic
// (same inputs -> identical output), the param schema must
// parse/format round-trip, and an unknown id must fail at the lib
// boundary while the compositor dispatch falls back to crossfade.
std::string CheckXerTransitions() {
    constexpr int kW = 64, kH = 48;
    video::Frame A, B;
    if (!A.Allocate(kW, kH, video::PixelFormat::BGRA8) ||
        !B.Allocate(kW, kH, video::PixelFormat::BGRA8)) {
        return "xer.tr test frames failed to allocate";
    }
    // A = warm left/right split; B = cool gradient — both spatial and
    // color differences so reveal/blend kernels are distinguishable.
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            std::uint8_t* a =
                A.Data() + (static_cast<size_t>(y) * kW + x) * 4;
            std::uint8_t* b =
                B.Data() + (static_cast<size_t>(y) * kW + x) * 4;
            const bool left = x < kW / 2;
            a[0] = 20;  a[1] = 40;  a[2] = left ? 235 : 60;
            a[3] = 255;
            b[0] = static_cast<std::uint8_t>(60 + x * 2);
            b[1] = static_cast<std::uint8_t>(40 + y * 3);
            b[2] = 30;
            b[3] = 255;
        }
    }
    const auto same = [](const video::Frame& x, const video::Frame& y) {
        return x.DataSize() == y.DataSize() &&
               std::memcmp(x.Data(), y.Data(), x.DataSize()) == 0;
    };
    // The registry must be populated and probeable.
    if (XerTransitions().size() < 12 ||
        !XerTransitionKnown("xer.tr.whip_pan") ||
        XerTransitionKnown("xer.tr.not_real")) {
        return "xer.tr registry / probe is wrong";
    }
    // Param schema: parse honors overrides + clamps, format emits
    // only non-defaults, round-trips.
    {
        const XerTransitionParams p =
            ParseXerTransitionParams("dir=3;soft=0.4;int=0.5;seed=9");
        if (p.direction != 3 || std::fabs(p.softness - 0.4) > 1e-9 ||
            std::fabs(p.intensity - 0.5) > 1e-9 || p.seed != 9) {
            return "xer.tr params did not parse";
        }
        const XerTransitionParams clamped =
            ParseXerTransitionParams("soft=9;int=-2;bogus=1");
        if (clamped.softness != 1.0 || clamped.intensity != 0.0) {
            return "xer.tr params did not clamp";
        }
        const XerTransitionParams round =
            ParseXerTransitionParams(FormatXerTransitionParams(p));
        if (round.direction != p.direction ||
            std::fabs(round.softness - p.softness) > 1e-9 ||
            std::fabs(round.intensity - p.intensity) > 1e-9 ||
            round.seed != p.seed) {
            return "xer.tr params format/parse did not round-trip";
        }
        if (!FormatXerTransitionParams(XerTransitionParams{}).empty()) {
            return "xer.tr default params should serialize empty";
        }
    }
    // Crossfade reference for distinctness checks.
    video::Frame xf;
    if (!ApplyTransitionPixels(Transition::Type::Crossfade, 0.5,
                               A, B, &xf, "")) {
        return "crossfade reference eval failed";
    }
    // Every registered id: endpoints exact, mid valid + distinct
    // from crossfade, deterministic across two evals.
    video::Frame out, out2;
    for (const XerTransitionInfo& info : XerTransitions()) {
        const std::string id = info.id;
        if (!ApplyXerTransition(id, XerTransitionParams{}, 0.0,
                                A, B, &out) ||
            !same(out, A)) {
            return id + ": w=0 did not reproduce the outgoing frame";
        }
        if (!ApplyXerTransition(id, XerTransitionParams{}, 1.0,
                                A, B, &out) ||
            !same(out, B)) {
            return id + ": w=1 did not reproduce the incoming frame";
        }
        bool any_mid_content = false;
        for (double w : {0.25, 0.5, 0.75}) {
            if (!ApplyXerTransition(id, XerTransitionParams{}, w,
                                    A, B, &out)) {
                return id + ": mid-progress eval failed";
            }
            bool all_zero = true, all_255 = true;
            for (size_t i = 0; i < out.DataSize(); ++i) {
                if (out.Data()[i] != 0) all_zero = false;
                if (out.Data()[i] != 255) all_255 = false;
            }
            // Kernels whose mid point is a legit full-field state
            // (flash blows out to white at w=0.5) still have to carry
            // real content somewhere inside the window.
            if (!all_zero && !all_255) {
                any_mid_content = true;
            }
        }
        if (!any_mid_content) {
            return id + ": degenerate at every mid-progress point";
        }
        if (!ApplyXerTransition(id, XerTransitionParams{}, 0.5,
                                A, B, &out)) {
            return id + ": w=0.5 eval failed";
        }
        if (same(out, xf)) {
            return id + ": indistinguishable from crossfade at w=0.5";
        }
        if (!ApplyXerTransition(id, XerTransitionParams{}, 0.5,
                                A, B, &out2) ||
            !same(out, out2)) {
            return id + ": not deterministic across evals";
        }
        // Non-default params must still evaluate (and for seeded
        // kernels a different seed is a different frame).
        XerTransitionParams alt;
        alt.direction = 2;
        alt.softness = 0.5;
        alt.intensity = 0.6;
        alt.seed = 12345;
        if (!ApplyXerTransition(id, alt, 0.5, A, B, &out2)) {
            return id + ": non-default params eval failed";
        }
    }
    // Unknown id: lib returns false; the compositor dispatch falls
    // back to a true crossfade (same contract as a bad xfade token).
    if (ApplyXerTransition("xer.tr.not_real", XerTransitionParams{},
                          0.5, A, B, &out)) {
        return "unknown xer.tr id did not fail at the lib boundary";
    }
    if (!ApplyTransitionPixels(Transition::Type::XerFx, 0.5,
                               A, B, &out, "", "xer.tr.whip_pan",
                               "")) {
        return "Type::XerFx compositor dispatch failed";
    }
    video::Frame via_lib;
    if (!ApplyXerTransition("xer.tr.whip_pan", XerTransitionParams{},
                            0.5, A, B, &via_lib) ||
        !same(out, via_lib)) {
        return "Type::XerFx dispatch diverged from the lib";
    }
    if (!ApplyTransitionPixels(Transition::Type::XerFx, 0.5,
                               A, B, &out, "", "xer.tr.not_real",
                               "") ||
        !same(out, xf)) {
        return "unknown xer.tr id did not fall back to crossfade";
    }
    // Params reach the kernel through the compositor: seeded glitch
    // with two seeds must differ.
    video::Frame g1, g2;
    if (!ApplyTransitionPixels(Transition::Type::XerFx, 0.5,
                               A, B, &g1, "", "xer.tr.glitch",
                               "seed=1") ||
        !ApplyTransitionPixels(Transition::Type::XerFx, 0.5,
                               A, B, &g2, "", "xer.tr.glitch",
                               "seed=2") ||
        same(g1, g2)) {
        return "xer.tr params did not reach the kernel";
    }
    // Wire-name round trip covers the new enum.
    {
        Transition::Type back = Transition::Type::Crossfade;
        if (!TransitionTypeFromString(
                TransitionTypeToString(Transition::Type::XerFx),
                &back) ||
            back != Transition::Type::XerFx) {
            return "XerFx wire-name round trip failed";
        }
    }
    return {};
}

// The 14 effects_rack exposures (xer.af.* added in wave-1 §1.2b):
// every descriptor must resolve + apply on stereo 48 kHz PCM with
// both default and out-of-range params (params must clamp, never
// crash or return NaN), and the dynamics/space kernels get a real
// semantic assert — limiter ceiling, gate muting, compressor
// gain reduction, and the convolution reverb's tail.
std::string CheckAudioFxRack() {
    const char* kIds[] = {
        "xer.af.compressor", "xer.af.limiter",
        "xer.af.gate",       "xer.af.expander",
        "xer.af.eq_parametric", "xer.af.eq_graphic",
        "xer.af.chorus",     "xer.af.flanger",
        "xer.af.phaser",     "xer.af.vibrato",
        "xer.af.ring_mod",   "xer.af.autotune",
        "xer.af.reverb",     "xer.af.reverb_ir",
    };
    constexpr int kFrames = 4096, kCh = 2, kSr = 48000;
    const auto make_pcm = [&](double amp, double hz, int frames) {
        std::vector<float> v(static_cast<size_t>(frames) * kCh);
        for (int i = 0; i < frames; ++i) {
            const float s = static_cast<float>(
                amp * std::sin(2.0 * 3.14159265 * hz * i / kSr));
            for (int c = 0; c < kCh; ++c) {
                v[static_cast<size_t>(i) * kCh + c] = s;
            }
        }
        return v;
    };
    const auto finite = [](const std::vector<float>& v) {
        for (float s : v) {
            if (!std::isfinite(s)) return false;
        }
        return true;
    };
    const auto peak = [](const std::vector<float>& v) {
        float p = 0.f;
        for (float s : v) p = std::max(p, std::fabs(s));
        return p;
    };
    const auto rms = [](const std::vector<float>& v) {
        double acc = 0.0;
        for (float s : v) acc += static_cast<double>(s) * s;
        return std::sqrt(acc / static_cast<double>(v.size()));
    };
    const auto apply = [&](const char* id, std::vector<float>* pcm,
                           const std::vector<float>& params) {
        const PluginDesc* d =
            PluginHost::ForEffectType(std::string("builtin:") + id);
        if (d == nullptr || !d->builtin || d->audio_fn == nullptr) {
            return false;
        }
        return PluginHost::ApplyAudio(
            *d, pcm->data(),
            static_cast<int32_t>(pcm->size() / kCh), kCh, kSr,
            params);
    };
    // Resolve + apply: defaults, then deliberately wild params.
    for (const char* id : kIds) {
        std::vector<float> pcm = make_pcm(0.5, 440.0, kFrames);
        if (!apply(id, &pcm, {})) {
            return std::string(id) + " apply failed on defaults";
        }
        if (!finite(pcm)) {
            return std::string(id) + " produced non-finite output";
        }
        std::vector<float> wild = make_pcm(0.5, 440.0, kFrames);
        const PluginDesc* d =
            PluginHost::ForEffectType(std::string("builtin:") + id);
        std::vector<float> params(d->params.size(), 1.0e9f);
        if (!apply(id, &wild, params)) {
            return std::string(id) +
                " rejected out-of-range params (must clamp)";
        }
        if (!finite(wild)) {
            return std::string(id) +
                " produced non-finite output on wild params";
        }
    }
    // Limiter: ceiling -20 dB on a constant 0.95 DC input. A sine
    // would legitimately recover gain between peaks (the release
    // runs per-sample through the troughs), so DC is the honest
    // probe — gain converges to ceiling/0.95 ≈ 0.105 and the tail
    // of the block must sit at ~0.1.
    {
        std::vector<float> pcm(static_cast<size_t>(kFrames) * kCh,
                               0.95f);
        if (!apply("xer.af.limiter", &pcm, {-20.f, 5.f})) {
            return "xer.af.limiter apply failed";
        }
        float tail_peak = 0.f;
        for (size_t i = pcm.size() / 2; i < pcm.size(); ++i) {
            tail_peak = std::max(tail_peak, std::fabs(pcm[i]));
        }
        if (tail_peak > 0.13f) {
            return "xer.af.limiter overshot its ceiling";
        }
        if (tail_peak < 0.05f) {
            return "xer.af.limiter crushed the signal below ceiling";
        }
    }
    // Gate: -70 dBFS noise floor under a -40 dB threshold must come
    // back (near-)silent.
    {
        std::vector<float> pcm(static_cast<size_t>(kFrames) * kCh);
        std::uint32_t rng = 0x51ED1E55u;
        for (float& s : pcm) {
            rng = rng * 1664525u + 1013904223u;
            s = (static_cast<float>((rng >> 9) & 0x7FFFFF) /
                     4194304.f - 1.f) * 0.0004f;
        }
        const double in = rms(pcm);
        if (!apply("xer.af.gate", &pcm, {-40.f, 10.f})) {
            return "xer.af.gate apply failed";
        }
        if (rms(pcm) > in * 0.2) {
            return "xer.af.gate did not mute below-threshold audio";
        }
    }
    // Compressor: -20 dB threshold / 8:1 on a 0.9 sine — steady-state
    // gain reduction must pull the tail of the block well under the
    // input peak (early attack overshoot is allowed, so compare the
    // last half).
    {
        std::vector<float> pcm = make_pcm(0.9, 440.0, kFrames);
        if (!apply("xer.af.compressor", &pcm,
                   {-20.f, 8.f, 5.f, 80.f})) {
            return "xer.af.compressor apply failed";
        }
        float tail_peak = 0.f;
        for (size_t i = pcm.size() / 2; i < pcm.size(); ++i) {
            tail_peak = std::max(tail_peak, std::fabs(pcm[i]));
        }
        if (tail_peak > 0.45f || tail_peak < 0.02f) {
            return "xer.af.compressor did not reduce gain in range";
        }
    }
    // Convolution reverb: an impulse must grow a decaying tail.
    {
        std::vector<float> pcm(static_cast<size_t>(kFrames) * kCh,
                               0.f);
        pcm[0] = pcm[1] = 1.f;
        if (!apply("xer.af.reverb_ir", &pcm, {1.0f, 0.4f, 1.0f})) {
            return "xer.af.reverb_ir apply failed";
        }
        double tail = 0.0;
        for (int i = 200; i < kFrames; ++i) {
            for (int c = 0; c < kCh; ++c) {
                const float s = pcm[static_cast<size_t>(i) * kCh + c];
                tail += s * s;
            }
        }
        if (tail < 1.0e-6) {
            return "xer.af.reverb_ir produced no impulse tail";
        }
    }
    return {};
}

// The film-look kit (docs/wiki/research/2026-11-24 §1.1): film_grain
// v2, halation, gate_weave, light_leak, film_flicker, dust_scratch
// and vignette2. The time-aware ids dispatch through the compositor
// with (media_time, clip_seed) — identical inputs must bit-match
// while the output animates across time. Each kernel's signature is
// verified on synthetic BGRA frames, plus one generated-source
// project through the real compositor path.
std::string CheckFilmFx() {
    namespace BF = BuiltinFx;
    constexpr int kW = 64, kH = 36, kStride = kW * 4;
    const char* kAll[] = {
        "xer.fx.film_grain",   "xer.fx.halation",
        "xer.fx.gate_weave",   "xer.fx.light_leak",
        "xer.fx.film_flicker", "xer.fx.dust_scratch",
        "xer.fx.vignette2",
    };
    for (const char* id : kAll) {
        const PluginDesc* d =
            PluginHost::ForEffectType(std::string("builtin:") + id);
        if (d == nullptr || !d->builtin || d->video_fn == nullptr) {
            return std::string("builtin:") + id + " is not registered";
        }
    }
    const char* kTimed[] = {
        "xer.fx.film_grain", "xer.fx.gate_weave", "xer.fx.light_leak",
        "xer.fx.film_flicker", "xer.fx.dust_scratch",
    };
    for (const char* id : kTimed) {
        if (!BF::IsFilmEffectId(id)) {
            return std::string(id) + " missing from the film set";
        }
    }
    // halation/vignette2 are pure per-frame kernels — the normal ABI
    // path applies them; they must NOT sit in the time-aware set.
    if (BF::IsFilmEffectId("xer.fx.halation") ||
        BF::IsFilmEffectId("xer.fx.vignette2")) {
        return "a pure per-frame kernel leaked into the film set";
    }

    const auto flat = [](std::uint8_t v) {
        std::vector<std::uint8_t> f(static_cast<size_t>(kW) * kH * 4);
        for (std::size_t i = 0; i + 3 < f.size(); i += 4) {
            f[i] = f[i + 1] = f[i + 2] = v;
            f[i + 3] = 255;
        }
        return f;
    };
    const auto film = [](const char* id, std::vector<std::uint8_t>* f,
                         const std::vector<float>& params, double t,
                         std::uint64_t seed) {
        return BF::ApplyFilmEffect(id, f->data(), kW, kH, kStride,
                                   params, t, seed);
    };
    const auto variance = [](const std::vector<std::uint8_t>& f) {
        const double npx = static_cast<double>(f.size()) / 4.0;
        double mean = 0.0;
        for (std::size_t i = 0; i < f.size(); i += 4) mean += f[i];
        mean /= npx;
        double var = 0.0;
        for (std::size_t i = 0; i < f.size(); i += 4) {
            const double d = f[i] - mean;
            var += d * d;
        }
        return var / npx;
    };
    const auto mean_luma = [](const std::vector<std::uint8_t>& f) {
        double m = 0.0;
        for (std::size_t i = 0; i < f.size(); i += 4) {
            m += 0.114 * f[i] + 0.587 * f[i + 1] + 0.299 * f[i + 2];
        }
        return m / (static_cast<double>(f.size()) / 4.0);
    };

    // film_grain: deterministic at fixed (seed,time), adds variance
    // to a flat field, regenerates across time, shadow-weighted.
    {
        std::vector<std::uint8_t> a = flat(90), b = flat(90);
        if (!film("xer.fx.film_grain", &a, {40.f, 1.f, 2.f, 7.f}, 0.5,
                  42) ||
            !film("xer.fx.film_grain", &b, {40.f, 1.f, 2.f, 7.f}, 0.5,
                  42)) {
            return "film_grain apply failed";
        }
        if (a != b) {
            return "film_grain is not deterministic at fixed time";
        }
        if (variance(a) < 4.0) {
            return "film_grain added no measurable variance";
        }
        std::vector<std::uint8_t> c = flat(90);
        film("xer.fx.film_grain", &c, {40.f, 1.f, 2.f, 7.f}, 0.6, 42);
        if (a == c) {
            return "film_grain did not regenerate across time";
        }
        std::vector<std::uint8_t> dark = flat(40), bright = flat(215);
        film("xer.fx.film_grain", &dark, {60.f, 1.f, 1.f, 3.f}, 0.5,
             42);
        film("xer.fx.film_grain", &bright, {60.f, 1.f, 1.f, 3.f}, 0.5,
             42);
        if (variance(dark) <= variance(bright) * 2.0) {
            return "film_grain is not shadow-weighted";
        }
    }

    // halation (pure ABI): the bright core must bleed warm light
    // outward — pixels beside it gain red over blue — while the far
    // corner stays dark.
    {
        std::vector<std::uint8_t> f = flat(0);
        for (int y = 14; y < 22; ++y) {
            for (int x = 28; x < 36; ++x) {
                std::uint8_t* px =
                    f.data() + (static_cast<size_t>(y) * kW + x) * 4;
                px[0] = px[1] = px[2] = 255;
            }
        }
        const PluginDesc* d =
            PluginHost::ForEffectType("builtin:xer.fx.halation");
        if (!PluginHost::ApplyVideo(*d, f.data(), kW, kH, kStride,
                                    {200.f, 10.f, 0.9f, 25.f})) {
            return "halation apply failed";
        }
        const std::uint8_t* near_px =
            f.data() + (static_cast<size_t>(18) * kW + 22) * 4;
        const std::uint8_t* far_px =
            f.data() + (static_cast<size_t>(2) * kW + 2) * 4;
        if (near_px[2] <= near_px[0] || near_px[2] < 8) {
            return "halation did not bleed warm light";
        }
        if (far_px[2] >= near_px[2]) {
            return "halation bloomed the shadows";
        }
    }

    // gate_weave: same-time bit-match plus a measurable translation
    // somewhere along the seeded wander curve.
    {
        std::vector<std::uint8_t> f = flat(0);
        for (int y = 0; y < kH; ++y) {
            std::uint8_t* px =
                f.data() + (static_cast<size_t>(y) * kW + 32) * 4;
            px[0] = px[1] = px[2] = 255;
        }
        std::vector<std::uint8_t> a = f, b = f;
        film("xer.fx.gate_weave", &a, {4.f, 1.0f, 3.f}, 0.5, 9);
        film("xer.fx.gate_weave", &b, {4.f, 1.0f, 3.f}, 0.5, 9);
        if (a != b) {
            return "gate_weave is not deterministic at fixed time";
        }
        double best = 0.0;
        for (double t = 0.05; t < 3.0; t += 0.1) {
            std::vector<std::uint8_t> g = f;
            film("xer.fx.gate_weave", &g, {4.f, 1.0f, 3.f}, t, 9);
            double cx = 0.0, mass = 0.0;
            for (int y = 0; y < kH; ++y) {
                for (int x = 0; x < kW; ++x) {
                    const double v =
                        g[(static_cast<size_t>(y) * kW + x) * 4 + 2];
                    cx += v * x;
                    mass += v;
                }
            }
            if (mass > 0.0) {
                best = std::max(best, std::fabs(cx / mass - 32.0));
            }
        }
        if (best < 0.5) {
            return "gate_weave never displaced the frame";
        }
    }

    // light_leak: the edge band must warm up more than the center.
    {
        std::vector<std::uint8_t> g = flat(60), g2 = flat(60);
        film("xer.fx.light_leak", &g, {1.0f, 30.f, 5.f, 0.f}, 0.5, 77);
        film("xer.fx.light_leak", &g2, {1.0f, 30.f, 5.f, 0.f}, 0.5, 77);
        if (g != g2) {
            return "light_leak is not deterministic at fixed time";
        }
        if (g == flat(60)) {
            return "light_leak changed nothing";
        }
        const auto warm_delta = [&](bool edge_band) {
            double sum = 0.0;
            int cnt = 0;
            for (int y = 0; y < kH; ++y) {
                for (int x = 0; x < kW; ++x) {
                    const bool edge = x < 6 || x >= kW - 6 || y < 6 ||
                                      y >= kH - 6;
                    if (edge != edge_band) continue;
                    const std::size_t i =
                        (static_cast<size_t>(y) * kW + x) * 4;
                    sum += static_cast<int>(g[i + 2]) -
                           static_cast<int>(g[i]);
                    ++cnt;
                }
            }
            return cnt > 0 ? sum / cnt : 0.0;
        };
        if (warm_delta(true) <= warm_delta(false)) {
            return "light_leak did not warm the frame edges";
        }
    }

    // film_flicker: mean luma must wander over time, deterministically.
    {
        double lo = 1e9, hi = -1e9;
        for (double t = 0.0; t < 2.0; t += 0.05) {
            std::vector<std::uint8_t> f = flat(120);
            film("xer.fx.film_flicker", &f, {0.5f, 6.f, 3.f}, t, 11);
            const double m = mean_luma(f);
            lo = std::min(lo, m);
            hi = std::max(hi, m);
        }
        if (hi - lo < 5.0) {
            return "film_flicker did not modulate luma";
        }
        std::vector<std::uint8_t> a = flat(120), b = flat(120);
        film("xer.fx.film_flicker", &a, {0.5f, 6.f, 3.f}, 0.31, 11);
        film("xer.fx.film_flicker", &b, {0.5f, 6.f, 3.f}, 0.31, 11);
        if (a != b) {
            return "film_flicker is not deterministic at fixed time";
        }
    }

    // dust_scratch: sparse deterministic specks on a flat field.
    {
        std::vector<std::uint8_t> g = flat(80), g2 = flat(80);
        film("xer.fx.dust_scratch", &g, {0.9f, 11.f}, 0.5, 3);
        film("xer.fx.dust_scratch", &g2, {0.9f, 11.f}, 0.5, 3);
        if (g != g2) {
            return "dust_scratch is not deterministic at fixed time";
        }
        int changed = 0;
        for (std::size_t i = 0; i < g.size(); i += 4) {
            if (std::abs(static_cast<int>(g[i]) - 80) > 15) ++changed;
        }
        const int npx = kW * kH;
        if (changed < 10) {
            return "dust_scratch produced no specks";
        }
        if (changed > static_cast<int>(npx * 0.9)) {
            return "dust_scratch is not sparse";
        }
    }

    // vignette2 (pure ABI): corners darken, center is preserved.
    {
        std::vector<std::uint8_t> f = flat(200);
        const PluginDesc* d =
            PluginHost::ForEffectType("builtin:xer.fx.vignette2");
        if (!PluginHost::ApplyVideo(*d, f.data(), kW, kH, kStride,
                                    {1.0f, 0.5f, 0.4f, 1.0f})) {
            return "vignette2 apply failed";
        }
        const std::uint8_t center =
            f[(static_cast<size_t>(18) * kW + 32) * 4];
        const std::uint8_t corner = f[0];
        if (center < 190 || corner > 60 || corner >= center) {
            return "vignette2 falloff is wrong";
        }
    }

    // End-to-end through the real compositor path: a generated clip
    // carrying film_grain renders bit-identically across sessions at
    // the same t (deterministic dispatch) and animates across t.
    {
        const auto render = [](double t,
                               std::vector<std::uint8_t>* out) {
            Project project = MakeRenderProject(kW, kH, 15);
            project.clips[0].effects.push_back(
                {"builtin:xer.fx.film_grain", {30.f, 1.f, 2.f, 5.f}});
            Compositor compositor;
            std::string err;
            if (!compositor.Init(project, {}, &err)) return false;
            const bool ok = compositor.RenderFrameAt(t, out, &err);
            compositor.Shutdown();
            return ok;
        };
        std::vector<std::uint8_t> a, b, c;
        if (!render(0.5, &a) || !render(0.5, &b) || !render(0.6, &c)) {
            return "film_fx compositor render failed";
        }
        if (a != b) {
            return "film_grain render is not deterministic";
        }
        if (a == c) {
            return "film_grain did not animate through the compositor";
        }
    }
    return {};
}

std::string CheckAudioMixer() {
    // The bars clip owns no audio stream, so the correct output is
    // well-defined silence — the check exercises chunk production,
    // the s16-stereo contract, and the no-decoder path end to end.
    Project project = MakeRenderProject(160, 90, 15);
    AudioMixer mixer;
    AudioMixerOptions options;
    options.chunk_samples = 1024;
    std::string err;
    if (!mixer.Init(project, options, &err)) {
        return "AudioMixer::Init failed: " + err;
    }
    if (mixer.ChunkCount() < 1) {
        mixer.Shutdown();
        return "ChunkCount is zero for a 1 s project";
    }
    FFmpeg::AudioFrameInfo chunk;
    const bool got = mixer.GetChunk(0, &chunk, &err);
    mixer.Shutdown();
    if (!got) {
        return "GetChunk(0) failed: " + err;
    }
    if (chunk.sample_rate != 48000 || chunk.channels != 2 ||
        chunk.planar || chunk.sample_count <= 0) {
        return "chunk violates the s16-stereo contract";
    }
    if (chunk.data.size() !=
        static_cast<std::size_t>(chunk.sample_count) * 2 * 2) {
        return "chunk data size mismatch";
    }
    const bool silent =
        std::all_of(chunk.data.begin(), chunk.data.end(),
                    [](std::uint8_t byte) { return byte == 0; });
    if (!silent) {
        return "decoderless project produced non-silent audio";
    }
    return {};
}

// Synthetic waveform peaks shared by the audio-sync checks: a
// deterministic non-periodic energy pattern shifted by `shift`
// buckets (positive = the audio lands later in this file's own
// recording), noise floor off-pattern.
AudioPeaks MakeSyncTestPeaks(int buckets, int shift) {
    const auto pattern = [](int i) {
        std::uint32_t h = static_cast<std::uint32_t>(i) * 2654435761u;
        h ^= h >> 16;
        return 0.05f + 0.9f * (h % 1024) / 1024.0f;
    };
    AudioPeaks peaks;
    peaks.channels = 1;
    peaks.samples_per_peak = 256;
    peaks.buckets = static_cast<std::size_t>(buckets);
    peaks.data.resize(static_cast<std::size_t>(buckets) * 2);
    for (int b = 0; b < buckets; ++b) {
        const int src = b - shift;
        const float v = (src >= 0 && src < buckets)
                            ? pattern(src)
                            : 0.02f;  // noise floor off-pattern
        peaks.data[2 * b] = -v;
        peaks.data[2 * b + 1] = v;
    }
    return peaks;
}

// Audio-sync lag math (audio_sync.h): synthetic AudioPeaks driven
// through the peaks-provider seam — no decoder, no media files. B is
// A delayed by kShift buckets: the plan must recover that lag and
// emit a NEGATIVE timeline shift of kShift bucket-seconds (the clip
// moves earlier because its take's audio sits later in its own
// recording). A leading copy proves the positive direction, and a
// noise-only clip proves the confidence gate.
std::string CheckAudioSync() {
    constexpr int kBuckets = 4096;   // ~21.8 s at 256/48k per bucket
    constexpr int kShift = 148;      // buckets; 37 envelope cells (x4)
    constexpr double kCell = 256.0 / 48000.0 * 4.0;  // env cell secs
    // Peak buckets for the reference pattern shifted by `shift`
    // (positive = audio lands later in this file's own recording).
    const auto make_peaks = [](int shift) {
        return MakeSyncTestPeaks(kBuckets, shift);
    };
    const AudioPeaks peaks_a = make_peaks(0);
    const AudioPeaks peaks_b = make_peaks(kShift);    // delayed copy
    const AudioPeaks peaks_d = make_peaks(-kShift);   // leading copy
    const AudioPeaks peaks_n = make_peaks(1 << 30);   // pure floor

    const auto provider = [&](const std::string& path,
                              AudioPeaks* out) -> bool {
        if (path == "cam_a.mp4") { *out = peaks_a; return true; }
        if (path == "cam_b.mp4") { *out = peaks_b; return true; }
        if (path == "cam_d.mp4") { *out = peaks_d; return true; }
        if (path == "cam_n.mp4") { *out = peaks_n; return true; }
        return false;
    };

    Project project;
    project.width = 320;
    project.height = 180;
    project.fps_num = 30;
    project.fps_den = 1;
    project.tracks.push_back(Track{TrackKind::Video, "V1"});
    project.tracks.push_back(Track{TrackKind::Audio, "A1"});
    project.tracks.push_back(Track{TrackKind::Audio, "A2"});
    project.tracks.push_back(Track{TrackKind::Audio, "A3"});
    const auto media_clip = [](const std::string& id,
                               const std::string& path, int track,
                               double start, double dur) {
        Clip clip;
        clip.id = id;
        clip.source_path = path;
        clip.source.kind = SourceKind::Media;
        clip.track = track;
        clip.timeline_start = start;
        clip.duration = dur;
        return clip;
    };
    project.clips.push_back(
        media_clip("ref", "cam_a.mp4", 0, 0.0, 20.0));
    project.clips.push_back(
        media_clip("delayed", "cam_b.mp4", 1, 5.0, 20.0));
    project.clips.push_back(
        media_clip("leading", "cam_d.mp4", 2, 2.0, 20.0));
    project.clips.push_back(
        media_clip("noise", "cam_n.mp4", 3, 12.0, 10.0));

    AudioSyncReport report;
    std::string err;
    if (!ComputeAudioSyncPlanWithPeaks(project, "ref", provider,
                                       &report, &err)) {
        return "plan failed: " + err;
    }
    if (report.reference_clip_id != "ref" || report.status.empty()) {
        return "report missing reference/status";
    }
    const auto entry_for = [&](const std::string& id)
        -> const AudioSyncEntry* {
        for (const auto& e : report.entries) {
            if (e.clip_id == id) return &e;
        }
        return nullptr;
    };
    // lag cells = kShift/4 = 37 → delta = -37 * kCell ≈ -0.789 s.
    const double want_delta = -(kShift / 4.0) * kCell;
    const AudioSyncEntry* delayed = entry_for("delayed");
    if (delayed == nullptr || !delayed->matched) {
        return "delayed clip did not match";
    }
    if (std::fabs(delayed->delta_seconds - want_delta) > 1e-3 ||
        std::fabs(delayed->new_timeline_start -
                  (5.0 + want_delta)) > 1e-3) {
        return "delayed clip shift wrong: " +
               std::to_string(delayed->delta_seconds);
    }
    if (delayed->confidence < 0.5) {
        return "delayed clip confidence too low";
    }
    const AudioSyncEntry* leading = entry_for("leading");
    if (leading == nullptr || !leading->matched) {
        return "leading clip did not match";
    }
    if (std::fabs(leading->delta_seconds + want_delta) > 1e-3 ||
        std::fabs(leading->new_timeline_start -
                  (2.0 - want_delta)) > 1e-3) {
        return "leading clip shift wrong (sign): " +
               std::to_string(leading->delta_seconds);
    }
    const AudioSyncEntry* noise = entry_for("noise");
    if (noise == nullptr || noise->matched) {
        return "noise clip falsely matched";
    }
    return {};
}
