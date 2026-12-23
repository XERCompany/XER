#include "ffmpeg_frame_source.h"
#include "flux/core/logger.h"
#include "media/base/time_constants.h"
#include <cmath>
#include <limits>
#include <algorithm>

namespace video {

// ─── helpers ────────────────────────────────────────────────────────────────

static XER::Flux::Core::Logger& Log() {
    static XER::Flux::Core::Logger logger;
    return logger;
}

static int64_t PresentationTime(int64_t ticks, double us_per_tick) {
    using namespace XER::Media;
    if (ticks == kNoTimestamp || us_per_tick <= 0) return kNoTimestamp;
    const double us = std::round(ticks * us_per_tick);
    if (us <= static_cast<double>(kNoTimestamp) ||
        us >= static_cast<double>(std::numeric_limits<TimeTicks>::max())) return kNoTimestamp;
    return static_cast<TimeTicks>(us);
}

// ─── FFmpegFrameSource ───────────────────────────────────────────────────────

bool FFmpegFrameSource::Open(const std::string& uri) {
    using namespace XER::Bridge::FFmpeg;

    if (!IsAvailable()) {
        Log().Error("FFmpegFrameSource", "FFmpeg bridge not available");
        return false;
    }

    Close();
    uri_ = uri;
    MediaInfo info;
    std::string err;
    if (!ProbeMedia(uri, &info, &err)) {
        Log().Error("FFmpegFrameSource", "ProbeMedia failed: " + err);
        return false;
    }

    for (const auto& s : info.streams) {
        if (s.media_type == "video") {
            stream_idx_    = s.index;
            width_         = s.width;
            height_        = s.height;
            total_frames_  = s.frame_count;
            // derive FPS: codec reports time_base; use fps from stream
            if (s.time_base_num > 0 && s.time_base_den > 0) {
                us_per_tick_ = static_cast<double>(s.time_base_num) *
                               XER::Media::kMicrosecondsPerSecond / s.time_base_den;
                // For video streams time_base is typically 1/fps or 1/90000
                // Use frame_count / duration as fallback
                if (s.duration > 0 && total_frames_ > 0) {
                    double dur_sec = static_cast<double>(s.duration) *
                                     s.time_base_num / s.time_base_den;
                    fps_ = (dur_sec > 0) ? total_frames_ / dur_sec : 30.0;
                } else {
                    fps_ = 30.0;
                }
            }
            break;
        }
    }

    if (stream_idx_ < 0) {
        Log().Error("FFmpegFrameSource", "No video stream found in: " + uri);
        return false;
    }

    is_open_  = true;
    decoded_  = false;
    Log().Info("FFmpegFrameSource",
               "Opened " + uri + " [" + std::to_string(width_) + "x" +
               std::to_string(height_) + " @ " +
               std::to_string(static_cast<int>(fps_)) + " fps]");
    return true;
}

void FFmpegFrameSource::Close() {
    stream_idx_ = -1;
    us_per_tick_ = 0;
    fps_ = 30.0;
    is_open_ = false;
    decoded_ = false;
    queue_.clear();
}

bool FFmpegFrameSource::DecodeAll() {
    using namespace XER::Bridge::FFmpeg;
    std::vector<VideoFrameInfo> raw;
    std::string err;
    int max_frames = (total_frames_ > 0) ? static_cast<int>(total_frames_) : 4096;
    if (!DecodeVideoFrames(uri_, stream_idx_, max_frames, &raw, &err)) {
        Log().Error("FFmpegFrameSource", "DecodeVideoFrames failed: " + err);
        return false;
    }
    for (auto& vf : raw) {
        auto f = MakeFrameFromInfo(vf);
        if (f) queue_.push_back(std::move(f));
    }
    decoded_ = true;
    Log().Info("FFmpegFrameSource",
               "Decoded " + std::to_string(queue_.size()) + " frames from " + uri_);
    return !queue_.empty();
}

std::shared_ptr<Frame> FFmpegFrameSource::MakeFrameFromInfo(
        XER::Bridge::FFmpeg::VideoFrameInfo& info) {
    if (info.width <= 0 || info.height <= 0 || info.data.empty()) return nullptr;
    // DecodeVideoFrames packs the planes. The decoder's original line sizes
    // may include alignment padding that is absent from info.data.
    std::vector<uint8_t> bgra;
    if (info.pixel_format == "bgra" || info.pixel_format == "bgra8") {
        bgra = std::move(info.data);
    } else {
        if (info.pixel_format == "rgba" || info.pixel_format == "rgba8") {
            bgra = std::move(info.data);
        } else {
            std::string error;
            if (!XER::Bridge::FFmpeg::ConvertVideoFrameToRgba(info, &bgra, &error)) {
                Log().Warning("FFmpegFrameSource", error);
                return nullptr;
            }
        }
        for (size_t i = 0; i + 3 < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
    }
    auto frame = std::make_shared<Frame>();
    if (!frame->Adopt(info.width, info.height, PixelFormat::BGRA8, std::move(bgra))) return nullptr;
    const auto pts = info.pts == XER::Media::kNoTimestamp ? info.best_effort_timestamp : info.pts;
    frame->SetPts(PresentationTime(pts, us_per_tick_));
    frame->Meta().fps = fps_;
    frame->Meta().is_keyframe = info.key_frame;
    return frame;
}

std::shared_ptr<Frame> FFmpegFrameSource::NextFrame() {
    if (!is_open_) return nullptr;
    if (!decoded_ && !DecodeAll()) return nullptr;
    if (queue_.empty()) return nullptr;
    auto f = queue_.front();
    queue_.pop_front();
    return f;
}

}  // namespace video
