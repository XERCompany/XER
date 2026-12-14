#pragma once

// Shared ffmpeg-probe page counting for multi-page image decoders
// (gif/tiff). Extracted from identical copies in gif_decoder.cc and
// tiff_decoder.cc: probe the container and report the video stream frame
// count as the page count.

#include <string>

#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"

namespace image {

inline int ProbePageCount(const std::string& path) {
    if (!XER::Bridge::FFmpeg::IsAvailable()) return 0;
    XER::Bridge::FFmpeg::MediaInfo info;
    std::string err;
    if (!XER::Bridge::FFmpeg::ProbeMedia(path, &info, &err)) return 0;
    for (auto& s : info.streams)
        if (s.media_type == "video") return s.frame_count > 0 ? static_cast<int>(s.frame_count) : 1;
    return 1;
}

}  // namespace image
