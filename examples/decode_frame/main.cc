#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    namespace ff = XER::Bridge::FFmpeg;
    if (argc < 2 || argc > 3) return 2;
    const bool all = argc == 3 && std::string(argv[2]) == "--all";
    std::vector<ff::VideoFrameInfo> frames;
    std::string error;
    if (!ff::DecodeVideoFrames(argv[1], -1, all ? 0 : 1, &frames, &error) || frames.empty()) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    std::vector<uint8_t> rgba;
    for (const auto& frame : frames) {
        if (!ff::ConvertVideoFrameToRgba(frame, &rgba, &error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        unsigned long long hash = 14695981039346656037ull;
        for (const auto byte : rgba) hash = (hash ^ byte) * 1099511628211ull;
        std::printf("%lld %d %d %016llx\n",
                    static_cast<long long>(frame.best_effort_timestamp), frame.width, frame.height, hash);
    }
}
