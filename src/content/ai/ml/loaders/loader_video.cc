#include "loader_video.h"

#include "wrapper/ffmpeg/ffmpeg_video_decoder.h"

#include <absl/strings/str_format.h>
#include <absl/strings/string_view.h>
#include <range/v3/view.hpp>

#include <cstring>
#include <stdexcept>

namespace XER::ML::Loaders {

Dataset LoaderVideo::Load(const std::string& path) {
    // Project-native decoding through the FFmpeg bridge — opencv's
    // VideoCapture was the only other frame source and opencv is no
    // longer a project dependency.
    Dataset cached;
    if (TryLoadCachedDataset(Name(), path, &cached)) {
        return cached;
    }

    XER::Bridge::FFmpeg::VideoDecoder decoder;
    std::string error;
    if (!decoder.Open(path, &error)) {
        throw std::runtime_error("VideoLoader: cannot open " + path +
                                 (error.empty() ? "" : ": " + error));
    }

    Dataset ds;
    std::vector<uint8_t> bgra;
    int width = 0, height = 0;
    while (decoder.NextFrame(bgra, width, height)) {
        // BGRA8 -> f32 [0,1], one row per frame (same flattening the
        // opencv loader produced, channel order differs: BGRA here vs
        // opencv's BGR — both are the file's native channel order).
        const std::size_t total = bgra.size();
        std::vector<float> row(total);
        for (std::size_t i = 0; i < total; ++i) {
            row[i] = static_cast<float>(bgra[i]) * (1.0f / 255.0f);
        }
        ds.X.push_back(std::move(row));
    }
    StoreCachedDataset(Name(), path, ds);
    return ds;
}

}  // namespace XER::ML::Loaders
