#include "mve_engine.h"

#include "content/video/video_frame.h"
#include "media/base/time_constants.h"
#include "media/decoders/decoder.h"
#include "video/frame_source.h"

#include <limits>

namespace XER::MVE {
namespace {

RgbaImage DecodePixels(const video::Frame& frame) {
    const int w = frame.Width(), h = frame.Height();
    const std::span<const uint8_t> bytes(frame.Data(), frame.DataSize());
    switch (frame.Format()) {
        case video::PixelFormat::RGBA8: return FromVideoPixels(bytes, w, h, Media::PixelFormat::kRGBA);
        case video::PixelFormat::BGRA8: return FromVideoPixels(bytes, w, h, Media::PixelFormat::kBGRA);
        case video::PixelFormat::NV12: return FromVideoPixels(bytes, w, h, Media::PixelFormat::kNV12);
        case video::PixelFormat::YUV420P: return FromVideoPixels(bytes, w, h, Media::PixelFormat::kI420);
    }
    return {};
}

std::optional<int64_t> Timestamp(Media::TimeTicks pts) {
    if (pts == Media::kNoTimestamp) return std::nullopt;
    return pts;
}

}  // namespace

VisionEngine::LiveFrame VisionEngine::ProcessVideoFrame(const video::Frame& frame, const LiveOptions& options) {
    return ProcessTimedFrame(DecodePixels(frame), options, Timestamp(frame.Pts()), {});
}

VisionEngine::LiveFrame VisionEngine::ProcessVideoFrame(const Content::Video::VideoFrame& frame,
                                                        const LiveOptions& options) {
    std::optional<int64_t> pts;
    const double seconds = frame.position_seconds;
    if (seconds >= 0 && seconds < Media::TimeTicksToSecondsF(std::numeric_limits<int64_t>::max())) {
        pts = Media::SecondsF(seconds);
    }
    return ProcessTimedFrame(FromVideoPixels(frame.bgra, frame.width, frame.height, Media::PixelFormat::kBGRA),
                             options, pts, frame.sequence);
}

VisionEngine::LiveFrame VisionEngine::ProcessVideoFrame(const Media::DecodedFrame& frame,
                                                        const LiveOptions& options) {
    // DecodedFrame also carries interleaved audio samples.
    if (frame.channels || frame.sample_rate) {
        ResetTracking();
        return {};
    }
    return ProcessTimedFrame(FromVideoPixels(frame.pixels, frame.width, frame.height, Media::PixelFormat::kBGRA),
                             options, Timestamp(frame.timestamp), {});
}

VisionEngine::LiveFrame VisionEngine::PumpVideo(video::FrameSource& source, const LiveOptions& options) {
    if (source.IsOpen()) {
        if (auto frame = source.NextFrame()) return ProcessVideoFrame(*frame, options);
    }
    ResetTracking();
    return {};
}

}  // namespace XER::MVE
