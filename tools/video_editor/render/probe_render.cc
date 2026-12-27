// render/probe_render.cc — body of `video_editor --probe-render`
// (hidden dev flag): headless self-check of the chromium render-port
// slice-1 primitives. Exercises VideoFramePool recycling, the
// owned/texture frame factories, AudioClock/WallClock time sources and
// FrameScheduler deadline/drop math. No UI, no GPU, no media files —
// the presenter class itself is verified by compile + the slice-2
// integration work.
#include <cmath>
#include <cstdio>
#include <vector>

#include "frame_scheduler.h"
#include "video_frame.h"

namespace XER::VideoEditor::Render {
namespace {

bool Nearly(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

}  // namespace

int RunRenderProbe() {
    int failures = 0;
    const auto check = [&failures](bool ok, const char* name) {
        std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", name);
        if (!ok) {
            ++failures;
        }
    };

    std::printf("=== video_editor --probe-render "
                "(chromium-port slices 1+2) ===\n");

    // ---- VideoFramePool: storage recycles through release ----
    {
        VideoFramePool pool;
        const std::uint8_t* first = nullptr;
        {
            auto f = pool.Acquire(VideoPixelFormat::kBGRA8,
                                  VideoSize{320, 240}, VideoRect{},
                                  /*ts*/ 1000, /*dur*/ 33333);
            check(f && f->IsMappable() && f->planes() == 1 &&
                      f->stride(0) == 320 * 4,
                  "pool acquire: BGRA8 layout");
            check(f && f->visible_rect() ==
                           VideoRect{0, 0, 320, 240} &&
                      f->timestamp_us() == 1000,
                  "pool acquire: metadata");
            first = f->data(0);
            f->data(0)[0] = 0xAB;
        }  // last ref dies -> storage returns to the pool
        auto g = pool.Acquire(VideoPixelFormat::kBGRA8,
                              VideoSize{320, 240}, VideoRect{}, 2000,
                              33333);
        check(g && g->data(0) == first && g->data(0)[0] == 0xAB,
              "pool reuse: same storage, zero-copy");
        const auto st = pool.stats();
        // idle_buffers is 0 here: the only storage went back to the
        // pool on release and was immediately re-acquired by `g`.
        check(st.pool_hits == 1 && st.pool_misses == 1 &&
                  st.returned == 1 && st.idle_buffers == 0,
              "pool stats: hit/miss/returned accounting");
        // A different size is a different key — no false sharing.
        auto h = pool.Acquire(VideoPixelFormat::kBGRA8,
                              VideoSize{64, 64}, VideoRect{}, 0, 0);
        check(h && h->data(0) != first, "pool keying: size+format");
    }

    // ---- SharePixels + alias-safe recycling (slice 2, R9) ----
    {
        VideoFramePool pool;
        std::shared_ptr<const std::vector<std::uint8_t>> alias;
        {
            auto f = pool.Acquire(VideoPixelFormat::kBGRA8,
                                  VideoSize{160, 90}, VideoRect{},
                                  /*ts*/ 0, /*dur*/ 33333);
            check(f != nullptr, "SharePixels: pooled frame acquired");
            f->data(0)[7] = 0x5A;
            alias = f->SharePixels();
            // Zero-copy alias: same storage, contents visible.
            check(alias && alias->data() == f->data(0) &&
                      (*alias)[7] == 0x5A,
                  "SharePixels: aliases the plane storage");
        }  // frame dies while the alias is still live
        auto st = pool.stats();
        // The dying frame was NOT the sole owner (alias outstanding)
        // — the storage must not go back on the idle deque where the
        // next Acquire could overwrite the reader's pixels.
        check(st.returned == 0 && st.aliased_frees == 1 &&
                  st.idle_buffers == 0,
              "pool: aliased storage never recycles under a reader");
        check((*alias)[7] == 0x5A,
              "SharePixels: alias outlives the frame");
        auto g = pool.Acquire(VideoPixelFormat::kBGRA8,
                              VideoSize{160, 90}, VideoRect{}, 0, 0);
        check(g && g->data(0) != alias->data(),
              "pool: alias excluded from reuse");
        alias.reset();
        g.reset();
        // A fresh death with no aliases recycles normally again.
        {
            auto k = pool.Acquire(VideoPixelFormat::kBGRA8,
                                  VideoSize{160, 90}, VideoRect{}, 0,
                                  0);
        }
        st = pool.stats();
        // g's death returned its storage (k's acquire re-used it),
        // then k's death returned it again — unaliased frames recycle
        // exactly as before the guard.
        check(st.returned == 2 && st.idle_buffers == 1,
              "pool: unaliased storage still recycles");
    }

    // ---- WrapOwnedMemory: SharePixels on the adopted buffer ----
    {
        std::vector<std::uint8_t> px(32 * 32 * 4, 0x22);
        const std::uint8_t* raw = px.data();
        auto f = VideoFrame::WrapOwnedMemory(
            VideoPixelFormat::kBGRA8, VideoSize{32, 32}, VideoRect{},
            0, 0, std::move(px));
        const auto alias = f ? f->SharePixels() : nullptr;
        check(alias && alias->data() == raw &&
                  alias->size() == 32 * 32 * 4,
              "SharePixels: owned-memory frame shares its buffer");
    }

    // ---- WrapOwnedMemory: adopts the caller's buffer ----
    {
        std::vector<std::uint8_t> px(64 * 64 * 4, 0x11);
        const std::uint8_t* raw = px.data();
        auto f = VideoFrame::WrapOwnedMemory(
            VideoPixelFormat::kBGRA8, VideoSize{64, 64}, VideoRect{},
            500, 0, std::move(px));
        check(f && f->data(0) == raw && f->data(0)[0] == 0x11,
              "WrapOwnedMemory: adopts buffer without copy");
    }

    // ---- WrapTexture: opaque handle + mailbox release ----
    {
        bool released = false;
        {
            auto f = VideoFrame::WrapTexture(
                VideoPixelFormat::kNV12, VideoSize{1920, 1080},
                VideoRect{}, 0, 0,
                VideoTexture{reinterpret_cast<void*>(0xDEAD),
                             /*subresource*/ 3, /*generation*/ 7},
                [&released] { released = true; });
            check(f && !f->IsMappable() &&
                      f->storage_type() ==
                          VideoFrameStorage::kOpaqueTexture &&
                      f->texture().subresource == 3 &&
                      f->texture().generation == 7,
                  "WrapTexture: opaque handle metadata");
        }
        check(released, "WrapTexture: mailbox release on last ref");
    }

    {
        VideoFramePool pool;
        for (int i = 0; i < 100; ++i) {
            auto frame = pool.Acquire(VideoPixelFormat::kBGRA8, VideoSize{640, 360},
                                      VideoRect{}, i * 40000, 40000);
            check(bool(frame), "surface acquire");
        }
        check(pool.stats().pool_misses == 1 && pool.stats().pool_hits == 99,
              "surface reuse after warmup");
        pool.Flush();
        check(pool.stats().idle_bytes == 0, "release idle surfaces on resize");
    }

    // ---- AudioClockTimeSource: media time from samples ----
    {
        AudioClockTimeSource clock(48000);
        clock.Start(0.0);
        clock.WroteAudioSamples(4800);
        check(Nearly(clock.MediaTimeSeconds(), 0.1),
              "audio clock: front_timestamp = written/rate");
        clock.SetBaseTime(2.5);  // seek rebase zeroes the accumulator
        check(Nearly(clock.MediaTimeSeconds(), 2.5),
              "audio clock: SetBaseTime rebase");
    }

    // ---- WallClockTimeSource: manual now_fn determinism ----
    {
        double now = 10.0;
        WallClockTimeSource clock([&now] { return now; });
        clock.Start(1.0);
        clock.SetPlaybackRate(2.0);
        now += 0.5;
        check(Nearly(clock.MediaTimeSeconds(), 2.0),
              "wall clock: anchor + wallDelta*rate");
        clock.Pause();
        now += 5.0;
        check(Nearly(clock.MediaTimeSeconds(), 2.0),
              "wall clock: pause freezes media time");
    }

    // ---- FrameScheduler: deadline window + drop accounting ----
    {
        AudioClockTimeSource clock(48000);
        clock.Start(0.0);
        clock.WroteAudioSamples(4800);  // media at 0.1 s
        FrameScheduler sched(&clock);
        sched.SetDisplayInterval(1.0 / 60.0);
        sched.SetMediaFrameDuration(1.0 / 30.0);

        const FrameTick t = sched.BeginFrame(/*wall_now*/ 1.0);
        check(Nearly(t.display_time_wall, 1.0 + 1.0 / 60.0, 1e-3),
              "scheduler: vsync-grid display time");
        // media_at_display = 0.1 + (1/60)*1.0; window spans one
        // display interval of playback.
        check(Nearly(t.deadline_min, 0.1 + 1.0 / 60.0, 1e-3) &&
                  Nearly(t.deadline_max, 0.1 + 2.0 / 60.0, 1e-3),
              "scheduler: deadline media window");

        // Present the due frame, then one 3 slots later — the two
        // skipped slots count as drops (rate 1 => step 1).
        sched.OnFramePresented(t.deadline_min);
        sched.OnFramePresented(t.deadline_min + 3.0 / 30.0);
        check(sched.counters().presented == 2 &&
                  sched.counters().dropped == 2,
              "scheduler: dropped-frame accounting");

        // Missed deadline: a tick whose deadline window expires in
        // media time with no present landing in it.
        clock.WroteAudioSamples(48000);  // media -> ~1.1 s
        sched.BeginFrame(1.2);           // outstanding window ~[1.117,1.133]
        clock.WroteAudioSamples(48000);  // media -> ~2.1 s: window passed
        sched.BeginFrame(1.4);           // observes the expiry
        check(sched.counters().missed_deadlines == 1,
              "scheduler: missed-deadline counting");

        check(Nearly(sched.preferred_render_interval(), 1.0 / 30.0),
              "scheduler: preferred render interval");
    }

    for (double fps : {24000.0/1001, 25.0, 60000.0/1001}) {
        double now = 0;
        WallClockTimeSource clock([&] { return now; });
        clock.Start(0);
        FrameScheduler scheduler(&clock);
        scheduler.SetMediaFrameDuration(1.0 / fps);
        for (int i = 0; i < 100; ++i) {
            now = i / fps;
            if (i == 50) clock.SetPlaybackRate(2);
            const auto tick = scheduler.BeginFrame(now);
            scheduler.OnFramePresented((i == 10 ? i-1 : i)/fps,
                tick.display_time_wall + (i % 10 == 0 ? .003 : 0));
        }
        const auto stats = scheduler.counters();
        check(stats.late == 10 && stats.repeated == 1 && Nearly(stats.max_lateness_ms, 3),
              "scheduler: injected late/repeat");
        std::printf("fps %.4f late %llu repeated %llu max_ms %.3f\n", fps,
                    static_cast<unsigned long long>(stats.late),
                    static_cast<unsigned long long>(stats.repeated), stats.max_lateness_ms);
    }
    std::printf("probe-render: %s\n",
                failures == 0 ? "ALL CHECKS PASSED" : "FAILURES");
    return failures == 0 ? 0 : 1;
}

}  // namespace XER::VideoEditor::Render
