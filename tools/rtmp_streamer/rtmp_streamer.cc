// xer_rtmp_streamer — CLI: stream a media file to an RTMP endpoint.
//
//   xer_rtmp_streamer <input-file> <rtmp-url> [--fast] [--loop N]
//
// Uses the project pipeline: content/streamer_rtmp over project
// sockets. --fast pushes without real-time pacing (default paces to
// the file's timestamps, like ffmpeg -re).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "content/streamer_rtmp/media_streamer.h"
#include "content/streamer_rtmp/rtmp_transport.h"

using namespace XER::Content::StreamerRtmp;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: xer_rtmp_streamer <input-file> <rtmp-url> [--fast] [--loop N]\n");
        return 2;
    }
    const std::string file = argv[1];
    const std::string url_text = argv[2];
    bool fast = false;
    int loop_count = 0;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--fast") == 0)
            fast = true;
        else if (std::strcmp(argv[i], "--loop") == 0 && i + 1 < argc)
            loop_count = std::atoi(argv[++i]);
    }

    const RtmpUrl url = ParseRtmpUrl(url_text);
    if (!url.valid) {
        std::fprintf(stderr, "invalid rtmp url: %s\n", url_text.c_str());
        return 2;
    }

    RtmpSocketTransport transport;
    std::string error;
    if (!transport.Connect(url.host, url.port, &error, url.tls)) {
        std::fprintf(stderr, "connect failed: %s\n", error.c_str());
        return 1;
    }

    MediaFileStreamer::Options options;
    options.realtime = !fast;
    options.loop_count = loop_count;
    MediaFileStreamer streamer(options);
    if (!streamer.StreamFile(file, url, &transport, &error)) {
        std::fprintf(stderr, "stream failed: %s\n", error.c_str());
        return 1;
    }
    const auto& st = streamer.stats();
    std::printf("done: %llu video + %llu audio packets, %llu media bytes\n",
                (unsigned long long)st.video_packets,
                (unsigned long long)st.audio_packets,
                (unsigned long long)st.bytes_sent);
    return 0;
}
