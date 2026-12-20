#include "wrapper/ffmpeg/ffmpeg_video_decoder.h"
#include "video/frame_layout.h"
#include "flux/core/flux_log.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"

#ifndef __STDC_CONSTANT_MACROS
#define __STDC_CONSTANT_MACROS
#endif
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswscale/swscale.h>
#include <libyuv.h>
}

#include <algorithm>
#include <climits>
#include <cstdio>
#include <mutex>

namespace XER::Bridge::FFmpeg {

namespace {

// Mirrors CollectAudioFrame() in ffmpeg_engine_bridge.cc: copies one decoded
// AVFrame into AudioFrameInfo with raw plane bytes so consumers can convert
// to whatever sample layout they need.
bool CollectTapAudioFrame(const AVFrame* frame,
                          int stream_index,
                          std::vector<AudioFrameInfo>* out_frames) {
    const AVSampleFormat sample_format =
        static_cast<AVSampleFormat>(frame->format);
    const int bytes_per_sample = av_get_bytes_per_sample(sample_format);
    if (bytes_per_sample <= 0) {
        return false;
    }
    const bool planar = av_sample_fmt_is_planar(sample_format) != 0;
#if LIBAVUTIL_VERSION_MAJOR >= 57
    const int channels = frame->ch_layout.nb_channels;
    // AV_CHANNEL_LAYOUT_NATIVE mask — a native bitmask exposes the
    // speaker position of each channel index (channel i is the i-th
    // lowest set bit). CUSTOM orders have no usable u.mask; UNSPEC
    // layouts surface as 0 — consumers fall back to count heuristics.
    const std::int64_t layout_mask =
        frame->ch_layout.order == AV_CHANNEL_ORDER_NATIVE
            ? static_cast<std::int64_t>(frame->ch_layout.u.mask)
            : 0;
#else
    const int channels = frame->channels;
    const std::int64_t layout_mask =
        static_cast<std::int64_t>(frame->channel_layout);
#endif
    const int plane_count = planar ? std::max(channels, 0) : 1;
    const int plane_size =
        frame->nb_samples * bytes_per_sample * (planar ? 1 : std::max(channels, 0));

    AudioFrameInfo info;
    info.stream_index = stream_index;
    info.sample_rate = frame->sample_rate;
    info.channels = channels;
    info.channel_layout = layout_mask;
    info.sample_count = frame->nb_samples;
    info.planar = planar;
    const char* fmt_name = av_get_sample_fmt_name(sample_format);
    info.sample_format = fmt_name != nullptr ? fmt_name : "";
    info.pts = frame->pts;
    info.best_effort_timestamp = frame->best_effort_timestamp;
    info.plane_sizes.reserve(static_cast<size_t>(plane_count));
    info.data.reserve(
        static_cast<size_t>(std::max(plane_count, 0) * std::max(plane_size, 0)));

    for (int plane = 0; plane < plane_count; ++plane) {
        if (frame->extended_data == nullptr ||
            frame->extended_data[plane] == nullptr) {
            return false;
        }
        info.plane_sizes.push_back(plane_size);
        const uint8_t* begin = frame->extended_data[plane];
        info.data.insert(info.data.end(), begin, begin + plane_size);
    }
    out_frames->push_back(std::move(info));
    return true;
}

}  // namespace

struct VideoDecoder::Impl {
#ifdef _WIN32
    AVFormatContext* fmt = nullptr;
    AVCodecContext* codec = nullptr;
    const AVCodec* decoder = nullptr;
    SwsContext* sws = nullptr;
    AVStream* stream = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    AVFrame* scaled = nullptr;
    int video_stream_index = -1;
    double fps = 30.0;
    double duration = 0.0;
    double position_seconds = -1.0;
    bool has_audio = false;
    int width = 0;
    int height = 0;

    // ---- Audio tap state ----
    // audio_tap is set via EnableAudioTap() before Open(). Everything else is
    // prepared in Open() and then used concurrently: NextFrame() (video
    // thread) pushes cloned packets under audio_mutex; ReadAudioFrames()
    // (audio thread) pops and decodes them under the same mutex.
    bool audio_tap = false;
    int audio_stream_index = -1;
    AVStream* audio_stream = nullptr;
    AVCodecContext* audio_codec = nullptr;
    const AVCodec* audio_codec_desc = nullptr;
    AVFrame* audio_frame = nullptr;
    std::deque<AVPacket*> audio_queue;
    std::mutex audio_mutex;
    std::atomic<bool> audio_demux_eof{false};
    std::atomic<bool> audio_flushed{false};
    std::atomic<bool> audio_drained{false};
    std::atomic<std::uint64_t> audio_epoch_{0};
    double audio_start_seconds = 0.0;

    // Consecutive av_read_frame() failures, counted across NextFrame()
    // calls. Reaching kDemuxErrorLimit is treated as demux EOF so a
    // persistently failing demuxer cannot starve the audio tap forever —
    // audio_drained is the only terminator for tap consumers and there is
    // no video-EOF signal on audio-only files.
    int demux_read_errors = 0;
    static constexpr int kDemuxErrorLimit = 3;

    // ~2048 AAC frames ≈ 40+ s of audio — bounds queue memory if the audio
    // consumer stalls; oldest packets are dropped first.
    static constexpr size_t kMaxQueuedAudioPackets = 2048;
    // Soft cap for the demux pump: the audio-only NextFrame path batches
    // 256 packets per call while ReadAudioFrames drains <=64 — uncapped
    // the queue hits the hard limit in a few calls and PushAudioPacket
    // drops the OLDEST (next-needed) packets, punching permanent silence
    // holes into the decoded stream (~30 s into mp3 playback). The pump
    // pauses at this mark instead; the demux position persists in fmt
    // and resumes on the next call.
    static constexpr size_t kQueuedAudioHighWater = 1024;

    // Lifetime count of audio packets lost to consumer back-pressure:
    // dropped from the queue front by the kMaxQueuedAudioPackets cap,
    // or skipped by a demux pump that found the queue already at the
    // high-water mark. Any non-zero value means decoded audio has a
    // silence hole, so the first loss is logged (see NoteAudioPacketDrop).
    std::atomic<std::uint64_t> dropped_audio_packets{0};

    // Counts one lost audio packet and logs once. Called under
    // audio_mutex from PushAudioPacket() and lock-free from the A/V
    // demux path — both callers are safe: the counter is atomic and
    // the log fires only on the 0->1 transition.
    void NoteAudioPacketDrop() {
        if (dropped_audio_packets.fetch_add(
                1, std::memory_order_relaxed) == 0) {
            XER::Flux::Core::LogWarning(
                "ffmpeg",
                "ffmpeg_video_decoder: audio tap losing packets "
                "(queue cap %zu) — decoded audio will gap",
                kMaxQueuedAudioPackets);
        }
    }

    size_t QueuedAudioPackets() {
        std::lock_guard<std::mutex> lock(audio_mutex);
        return audio_queue.size();
    }

    void PushAudioPacket(const AVPacket* src) {
        std::lock_guard<std::mutex> lock(audio_mutex);
        if (audio_queue.size() >= kMaxQueuedAudioPackets) {
            // Hard cap reached: the OLDEST (next-needed) packet goes,
            // punching a silence hole into decoded output — the bug
            // the high-water pump guards exist to prevent. Counted so
            // a stalled consumer is observable instead of silent.
            av_packet_free(&audio_queue.front());
            audio_queue.pop_front();
            NoteAudioPacketDrop();
        }
        AVPacket* clone = av_packet_alloc();
        if (clone != nullptr && av_packet_ref(clone, src) == 0) {
            audio_queue.push_back(clone);
        } else {
            av_packet_free(&clone);
        }
    }

    // Prepares audio_stream/audio_start_seconds and, when the tap is
    // enabled, opens the decode-side audio codec. Runs on every successful
    // Open() — both the A/V path and the audio-only path.
    void PrepareAudioStream() {
        if (!has_audio || audio_stream != nullptr) {
            return;
        }
        audio_stream = fmt->streams[audio_stream_index];
        audio_start_seconds =
            (audio_stream->start_time != AV_NOPTS_VALUE &&
             audio_stream->time_base.den > 0)
                ? std::max(0.0, audio_stream->start_time *
                                      av_q2d(audio_stream->time_base))
                : 0.0;
        if (audio_tap) {
            // Decode-side codec for the tapped packets; opened once here so
            // ReadAudioFrames() never touches avformat state.
            audio_codec_desc =
                avcodec_find_decoder(audio_stream->codecpar->codec_id);
            if (audio_codec_desc != nullptr) {
                audio_codec =
                    avcodec_alloc_context3(audio_codec_desc);
                if (audio_codec != nullptr &&
                    avcodec_parameters_to_context(audio_codec,
                                                  audio_stream->codecpar) >= 0 &&
                    avcodec_open2(audio_codec, audio_codec_desc,
                                  nullptr) == 0) {
                    // ready
                } else {
                    avcodec_free_context(&audio_codec);
                }
            }
        }
    }

    void ClearAudioQueue() {
        while (!audio_queue.empty()) {
            av_packet_free(&audio_queue.front());
            audio_queue.pop_front();
        }
    }

    void FlushAudioState() {
        audio_epoch_.fetch_add(1, std::memory_order_acq_rel);
        std::lock_guard<std::mutex> lock(audio_mutex);
        ClearAudioQueue();
        if (audio_codec != nullptr) {
            avcodec_flush_buffers(audio_codec);
        }
        audio_flushed = false;
        audio_drained = false;
        audio_demux_eof = false;
        demux_read_errors = 0;
    }

    void ReleaseAudio() {
        {
            std::lock_guard<std::mutex> lock(audio_mutex);
            ClearAudioQueue();
        }
        if (audio_codec != nullptr) {
            avcodec_free_context(&audio_codec);
        }
        if (audio_frame != nullptr) {
            av_frame_free(&audio_frame);
        }
        audio_codec = nullptr;
        audio_codec_desc = nullptr;
        audio_stream = nullptr;
        audio_stream_index = -1;
        audio_demux_eof = false;
        audio_flushed = false;
        audio_drained = false;
        demux_read_errors = 0;
    }

    void ReleaseCodec() {
        if (codec != nullptr) {
            avcodec_free_context(&codec);
        }
        if (sws != nullptr) {
            sws_freeContext(sws);
            sws = nullptr;
        }
        if (frame != nullptr) {
            av_frame_free(&frame);
        }
        if (scaled != nullptr) {
            av_frame_free(&scaled);
        }
        if (packet != nullptr) {
            av_packet_free(&packet);
        }
    }

    void ReleaseAll() {
        ReleaseCodec();
        ReleaseAudio();
        if (fmt != nullptr) {
            avformat_close_input(&fmt);
        }
        fmt = nullptr;
        stream = nullptr;
        video_stream_index = -1;
        audio_start_seconds = 0.0;
        // Reset per-session scalars to the fresh-decoder defaults: the
        // audio-only Open() path never assigns them, so without this a
        // reused decoder would report the previous file's geometry,
        // frame rate and position.
        width = 0;
        height = 0;
        fps = 30.0;
        position_seconds = -1.0;
    }
#else
    // EnableAudioTap() assigns impl_->audio_tap unconditionally, so the
    // member must exist off-Windows too. It is never read there (every
    // reader is _WIN32-only) — a pure compile sink, zero behavior change.
    bool audio_tap = false;
    struct Dummy {};
    Dummy dummy;
#endif
};

VideoDecoder::VideoDecoder() : impl_(std::make_unique<Impl>()) {}

VideoDecoder::~VideoDecoder() {
    Close();
}

void VideoDecoder::EnableAudioTap(bool enable) {
    impl_->audio_tap = enable;
}

bool VideoDecoder::Open(const std::string& path, std::string* error_out) {
    Close();
#ifdef _WIN32
    Impl& p = *impl_;
    p.packet = av_packet_alloc();
    p.frame = av_frame_alloc();
    p.scaled = av_frame_alloc();
    p.audio_frame = av_frame_alloc();
    if (p.packet == nullptr || p.frame == nullptr || p.scaled == nullptr ||
        p.audio_frame == nullptr) {
        if (error_out) *error_out = "alloc failed";
        Close();  // free whichever allocations did succeed
        return false;
    }
    if (avformat_open_input(&p.fmt, path.c_str(), nullptr, nullptr) != 0) {
        if (error_out) *error_out = "cannot open: " + path;
        Close();
        return false;
    }
    if (avformat_find_stream_info(p.fmt, nullptr) < 0) {
        if (error_out) *error_out = "no stream info";
        Close();
        return false;
    }
    p.video_stream_index = av_find_best_stream(p.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    // Cover art rides mp3/m4a/flac containers as an attached_pic
    // "video" stream. ProbeVideo filters it out at classification, but
    // av_find_best_stream happily returns it — the decode side must
    // agree or an audio file arrives as A/V and pumps its mjpeg cover
    // through the sws path (heap corruption observed on an mp3 whose
    // attached_pic stream carried stray packets; the mixer worker died
    // and preview went silent). Fall back to a real video stream if
    // one exists alongside the picture.
    if (p.video_stream_index >= 0 &&
        (p.fmt->streams[p.video_stream_index]->disposition &
         AV_DISPOSITION_ATTACHED_PIC) != 0) {
        int real_video = -1;
        for (unsigned i = 0; i < p.fmt->nb_streams; ++i) {
            const AVStream* s = p.fmt->streams[i];
            if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                (s->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
                real_video = static_cast<int>(i);
                break;
            }
        }
        p.video_stream_index = real_video;
    }
    p.audio_stream_index =
        av_find_best_stream(p.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    p.has_audio = p.audio_stream_index >= 0;
    p.duration = (p.fmt->duration != AV_NOPTS_VALUE)
        ? p.fmt->duration / static_cast<double>(AV_TIME_BASE) : 0.0;

    if (p.video_stream_index < 0) {
        // Audio-only container: succeed so the audio tap works.
        // codec/sws stay null, width/height stay 0, fps keeps its
        // 30.0 default; NextFrame() pumps the demuxer but returns false.
        if (!p.has_audio) {
            if (error_out) *error_out = "no decodable audio/video streams";
            Close();
            return false;
        }
        p.PrepareAudioStream();
        return true;
    }

    p.stream = p.fmt->streams[p.video_stream_index];
    p.decoder = avcodec_find_decoder(p.stream->codecpar->codec_id);
    if (p.decoder == nullptr) {
        if (error_out) *error_out = "unsupported codec";
        Close();
        return false;
    }
    p.codec = avcodec_alloc_context3(p.decoder);
    if (p.codec == nullptr ||
        avcodec_parameters_to_context(p.codec, p.stream->codecpar) < 0 ||
        avcodec_open2(p.codec, p.decoder, nullptr) < 0) {
        if (error_out) *error_out = "codec open failed";
        // codec may be non-null here — release it (and fmt) so IsOpen()
        // stays false and nothing leaks until the next Open/destruction.
        Close();
        return false;
    }
    p.width = p.codec->width;
    p.height = p.codec->height;
    const AVRational rate = p.stream->avg_frame_rate.den != 0
        ? p.stream->avg_frame_rate : p.stream->r_frame_rate;
    p.fps = (rate.num > 0 && rate.den > 0)
        ? av_q2d(rate) : 30.0;
    p.PrepareAudioStream();   // replaces the inline audio block
    p.sws = sws_getContext(p.width, p.height, p.codec->pix_fmt,
                           p.width, p.height, AV_PIX_FMT_BGRA,
                           SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (p.sws == nullptr) {
        if (error_out) *error_out = "sws init failed";
        // codec/audio state is fully opened at this point — release it so
        // IsOpen() reports closed instead of a half-initialized session.
        Close();
        return false;
    }
    return true;
#else
    if (error_out) *error_out = "video unsupported on this platform";
    return false;
#endif
}

void VideoDecoder::Close() {
#ifdef _WIN32
    impl_->ReleaseAll();
#endif
}

bool VideoDecoder::IsOpen() const {
#ifdef _WIN32
    // Keyed on opened objects rather than codec alone: audio-only
    // containers have no video codec but are fully usable through the
    // audio tap. audio_stream is only assigned on successful Open()
    // paths, so a failed Open still reports closed.
    return impl_->fmt != nullptr &&
           (impl_->codec != nullptr || impl_->audio_stream != nullptr);
#else
    return false;
#endif
}

bool VideoDecoder::NextFrame(std::vector<uint8_t>& bgra, int& width, int& height) {
#ifdef _WIN32
    Impl& p = *impl_;
    if (!IsOpen()) {
        return false;
    }
    bgra.clear();
    width = p.width;
    height = p.height;

    if (p.codec == nullptr) {
        // Audio-only container: no frames exist, but the demuxer must
        // keep being pumped or the audio tap starves. Each call moves a
        // bounded batch of packets into the tap queue, then reports
        // end-of-stream. Consumers loop NextFrame()/ReadAudioFrames()
        // until AudioDrained().
        constexpr int kPumpBudget = 256;
        for (int i = 0; i < kPumpBudget; ++i) {
            if (p.audio_tap && p.audio_codec != nullptr &&
                p.QueuedAudioPackets() >= Impl::kQueuedAudioHighWater) {
                // Consumer-bound: stop before the drop-cap can fire.
                // The unread demux position survives — the next
                // NextFrame() resumes right here.
                break;
            }
            const int read_ret = av_read_frame(p.fmt, p.packet);
            if (read_ret == AVERROR_EOF) {
                av_packet_unref(p.packet);
                p.audio_demux_eof = true;
                break;
            }
            if (read_ret < 0) {
                // Persistent read failure: after a few consecutive errors
                // treat the demuxer as exhausted so the audio flush path
                // still runs and AudioDrained() can become true.
                if (++p.demux_read_errors >= Impl::kDemuxErrorLimit) {
                    p.audio_demux_eof = true;
                }
                break;
            }
            p.demux_read_errors = 0;
            if (p.audio_tap &&
                p.packet->stream_index == p.audio_stream_index &&
                p.audio_codec != nullptr) {
                p.PushAudioPacket(p.packet);
            }
            av_packet_unref(p.packet);
        }
        return false;
    }

    // Canonical send/receive pacing: avcodec_send_packet may only be called
    // after avcodec_receive_frame reported EAGAIN (decoder input drained).
    // The previous version sent a packet then received at most one frame —
    // once the reorder buffer still held output, the next send_packet
    // returned EAGAIN and callers read that as end-of-stream, which made
    // playback loop at roughly the decoder's buffer depth (~2 s on some
    // files). Here we always drain receive first, feed input only on
    // EAGAIN, and flush with a NULL packet at demuxer EOF so buffered
    // frames still get delivered before the real end is reported.
    bool flushed = false;  // NULL packet already sent to drain the decoder
    for (int guard = 0; guard < 8192; ++guard) {
        const int recv_ret = avcodec_receive_frame(p.codec, p.frame);
        if (recv_ret == 0) {
            // Track presentation time for position reporting.
            const int64_t pts = p.frame->best_effort_timestamp !=
                                        AV_NOPTS_VALUE
                                    ? p.frame->best_effort_timestamp
                                    : p.frame->pts;
            if (pts != AV_NOPTS_VALUE && p.stream->time_base.den > 0) {
                p.position_seconds =
                    pts * av_q2d(p.stream->time_base);
            } else {
                // No timestamps: estimate from the previous reported
                // position so position still advances monotonically
                // across frames, seeks and loops.
                p.position_seconds =
                    (p.position_seconds < 0.0 ? 0.0 : p.position_seconds) +
                    1.0 / (p.fps > 0.0 ? p.fps : 30.0);
            }

            // A stream may switch resolution or format after Open().
            width = p.frame->width;
            height = p.frame->height;
            const auto bytes = video::detail::FrameBytes(width, height, video::PixelFormat::BGRA8);
            if (!bytes || bytes > bgra.max_size() || !p.frame->data[0]) {
                av_frame_unref(p.frame);
                return false;
            }
            bgra.resize(bytes);
            const auto format = static_cast<AVPixelFormat>(p.frame->format);
            bool converted = false;
            // Fast path: libyuv SIMD YUV->ARGB for the common pixel formats.
            // FOURCC_ARGB is 0xAARRGGBB -> bytes B,G,R,A = BGRA, matching the
            // canvas D2D1_BITMAP pixel format. Other formats fall back to
            // swscale.
            if (format == AV_PIX_FMT_YUV420P && p.frame->data[1] &&
                p.frame->data[2]) {
                converted = libyuv::I420ToARGB(
                    p.frame->data[0], p.frame->linesize[0],
                    p.frame->data[1], p.frame->linesize[1],
                    p.frame->data[2], p.frame->linesize[2], bgra.data(),
                    width * 4, width, height) == 0;
            } else if (format == AV_PIX_FMT_NV12 &&
                       p.frame->data[1]) {
                converted = libyuv::NV12ToARGB(
                    p.frame->data[0], p.frame->linesize[0],
                    p.frame->data[1], p.frame->linesize[1], bgra.data(),
                    width * 4, width, height) == 0;
            } else if (format == AV_PIX_FMT_YUV422P &&
                       p.frame->data[1] && p.frame->data[2]) {
                converted = libyuv::I422ToARGB(
                    p.frame->data[0], p.frame->linesize[0],
                    p.frame->data[1], p.frame->linesize[1],
                    p.frame->data[2], p.frame->linesize[2], bgra.data(),
                    width * 4, width, height) == 0;
            } else {
                p.sws = sws_getCachedContext(p.sws, width, height, format,
                    width, height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                uint8_t* dst[4] = {bgra.data()};
                int dst_stride[4] = {width * 4};
                converted = p.sws && sws_scale(p.sws, p.frame->data, p.frame->linesize,
                                                0, height, dst, dst_stride) == height;
            }
            av_frame_unref(p.frame);
            if (!converted) {
                bgra.clear();
                return false;
            }
            p.width = width;
            p.height = height;
            return true;
        }
        if (recv_ret == AVERROR_EOF) {
            // Decoder drained after the flush — genuine end of stream.
            return false;
        }
        if (recv_ret != AVERROR(EAGAIN)) {
            return false;  // real decode error
        }
        // EAGAIN → decoder is ready for more input.
        if (flushed) {
            return false;  // already flushed; nothing more will arrive
        }
        const int read_ret = av_read_frame(p.fmt, p.packet);
        if (read_ret == AVERROR_EOF) {
            av_packet_unref(p.packet);
            // Demuxer exhausted — tell the audio side no more packets will
            // arrive so it can flush and drain its decoder.
            p.audio_demux_eof = true;
            // Demuxer exhausted — flush once so the reorder tail still
            // produces frames; the next receive calls return them, then
            // AVERROR_EOF above reports the true end.
            avcodec_send_packet(p.codec, nullptr);
            flushed = true;
            continue;
        }
        if (read_ret < 0) {
            // Same persistent-failure guard as the audio-only pump: a
            // demuxer that keeps erroring must not starve the audio tap —
            // after a few consecutive errors mark demux EOF so the audio
            // side can flush and drain.
            if (++p.demux_read_errors >= Impl::kDemuxErrorLimit) {
                p.audio_demux_eof = true;
            }
            return false;
        }
        p.demux_read_errors = 0;
        if (p.packet->stream_index != p.video_stream_index) {
            // Audio packets are tapped into the shared queue instead of
            // being dropped — ReadAudioFrames() decodes them off-thread.
            if (p.audio_tap && p.packet->stream_index == p.audio_stream_index &&
                p.audio_codec != nullptr) {
                if (p.QueuedAudioPackets() >=
                    Impl::kQueuedAudioHighWater) {
                    // Same back-pressure guard as the audio-only pump:
                    // feeding past this mark only drives the queue into
                    // the hard cap, which drops the OLDEST (next-needed)
                    // packets. This loop cannot pause — video still needs
                    // the next packet — so the audio packet is skipped
                    // instead; the loss is counted and the hole lands at
                    // the queue tail, not under the decoder.
                    p.NoteAudioPacketDrop();
                } else {
                    p.PushAudioPacket(p.packet);
                }
            }
            av_packet_unref(p.packet);
            continue;
        }
        const int send_ret = avcodec_send_packet(p.codec, p.packet);
        av_packet_unref(p.packet);
        if (send_ret < 0) {
            return false;
        }
    }
    return false;
#else
    (void)bgra; (void)width; (void)height;
    return false;
#endif
}

bool VideoDecoder::Seek(double seconds) {
#ifdef _WIN32
    Impl& p = *impl_;
    if (!IsOpen()) {
        return false;
    }
    const double target =
        p.duration > 0.0 ? std::clamp(seconds, 0.0, p.duration)
                         : std::max(0.0, seconds);
    const int64_t ts =
        static_cast<int64_t>(target * static_cast<double>(AV_TIME_BASE));
    // stream_index -1 -> timestamps in AV_TIME_BASE units.
    int ret = avformat_seek_file(p.fmt, -1, INT64_MIN, ts, ts,
                                 AVSEEK_FLAG_BACKWARD);
    if (ret < 0) {
        const int fallback_stream =
            p.video_stream_index >= 0 ? p.video_stream_index
                                      : p.audio_stream_index;
        if (fallback_stream >= 0) {
            // av_seek_frame with a stream index expects the timestamp
            // in that stream's time_base — rescale from AV_TIME_BASE
            // (was: raw AV_TIME_BASE ts -> ~1e6/tb_ratio too far).
            const AVStream* fs = p.fmt->streams[fallback_stream];
            const int64_t stream_ts = av_rescale_q(
                ts, AV_TIME_BASE_Q, fs->time_base);
            ret = av_seek_frame(p.fmt, fallback_stream, stream_ts,
                                AVSEEK_FLAG_BACKWARD);
        }
    }
    if (ret < 0) {
        return false;
    }
    if (p.codec != nullptr) {
        avcodec_flush_buffers(p.codec);
    }
    // Audio side restarts from the same demux point: drop queued packets
    // from the old position and flush the audio decoder.
    p.FlushAudioState();
    p.position_seconds = target;
    return true;
#else
    (void)seconds;
    return false;
#endif
}

bool VideoDecoder::ReadAudioFrames(std::vector<AudioFrameInfo>* out,
                                   int max_frames) {
#ifdef _WIN32
    Impl& p = *impl_;
    if (!IsOpen() || out == nullptr) {
        return false;
    }
    if (p.audio_codec == nullptr || p.audio_frame == nullptr) {
        // No decode codec: either the tap was never enabled or the tapped
        // audio codec failed to open / has no decoder. When the tap WAS
        // requested, AudioDrained() must still be able to reach true once
        // the demuxer is exhausted and nothing is queued — otherwise
        // consumers looping NextFrame()/ReadAudioFrames() until
        // AudioDrained() spin forever (audio-only files have no video-EOF
        // signal as an alternate terminator).
        if (p.audio_tap && p.audio_demux_eof) {
            std::lock_guard<std::mutex> lock(p.audio_mutex);
            if (p.audio_queue.empty()) {
                p.audio_drained = true;
            }
        }
        return false;  // no audio stream or tap codec failed to open
    }
    const int limit = max_frames > 0 ? max_frames : INT_MAX;
    int produced = 0;
    // The mutex serializes this whole drain against PushAudioPacket()
    // (video thread) and FlushAudioState() (Seek/Close) — each call is
    // bounded to `limit` output frames so contention stays sub-millisecond.
    std::lock_guard<std::mutex> lock(p.audio_mutex);
    while (produced < limit) {
        const int recv_ret = avcodec_receive_frame(p.audio_codec, p.audio_frame);
        if (recv_ret == 0) {
            if (!CollectTapAudioFrame(p.audio_frame, p.audio_stream_index,
                                      out)) {
                av_frame_unref(p.audio_frame);
                return false;
            }
            ++produced;
            av_frame_unref(p.audio_frame);
            continue;
        }
        if (recv_ret == AVERROR_EOF) {
            p.audio_drained = true;
            break;
        }
        if (recv_ret != AVERROR(EAGAIN)) {
            return false;
        }
        // Decoder input drained — feed the next queued packet.
        AVPacket* queued = nullptr;
        if (!p.audio_queue.empty()) {
            queued = p.audio_queue.front();
            p.audio_queue.pop_front();
        }
        if (queued != nullptr) {
            const int send_ret = avcodec_send_packet(p.audio_codec, queued);
            av_packet_free(&queued);
            if (send_ret < 0) {
                return false;
            }
            continue;
        }
        if (p.audio_demux_eof && !p.audio_flushed) {
            // No more packets will ever arrive — flush once so delayed
            // frames still decode, then AVERROR_EOF above reports the end.
            avcodec_send_packet(p.audio_codec, nullptr);
            p.audio_flushed = true;
            continue;
        }
        break;  // queue empty and demux still live — wait for packets
    }
    return true;
#else
    (void)out; (void)max_frames;
    return false;
#endif
}

double VideoDecoder::GetAudioTimeBase() const {
#ifdef _WIN32
    Impl& p = *impl_;
    if (p.audio_stream == nullptr || p.audio_stream->time_base.den <= 0) {
        return 0.0;
    }
    return av_q2d(p.audio_stream->time_base);
#else
    return 0.0;
#endif
}

double VideoDecoder::GetAudioStartSeconds() const {
#ifdef _WIN32
    return impl_->audio_start_seconds;
#else
    return 0.0;
#endif
}

bool VideoDecoder::AudioDrained() const {
#ifdef _WIN32
    return impl_->audio_drained.load(std::memory_order_acquire);
#else
    return true;
#endif
}

std::uint64_t VideoDecoder::GetAudioEpoch() const {
#ifdef _WIN32
    return impl_->audio_epoch_.load(std::memory_order_acquire);
#else
    return 0;
#endif
}

std::size_t VideoDecoder::GetAudioTapQueueSize() const {
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(impl_->audio_mutex);
    return impl_->audio_queue.size();
#else
    return 0;
#endif
}

double VideoDecoder::GetPositionSeconds() const {
#ifdef _WIN32
    return impl_->position_seconds;
#else
    return -1.0;
#endif
}

bool VideoDecoder::HasAudio() const {
#ifdef _WIN32
    return impl_->has_audio;
#else
    return false;
#endif
}

double VideoDecoder::GetFps() const {
#ifdef _WIN32
    return impl_->fps > 0.0 ? impl_->fps : 30.0;
#else
    return 30.0;
#endif
}

double VideoDecoder::GetDurationSeconds() const {
#ifdef _WIN32
    return impl_->duration;
#else
    return 0.0;
#endif
}

int VideoDecoder::GetWidth() const {
#ifdef _WIN32
    return impl_->width;
#else
    return 0;
#endif
}

int VideoDecoder::GetHeight() const {
#ifdef _WIN32
    return impl_->height;
#else
    return 0;
#endif
}

}  // namespace XER::Bridge::FFmpeg
