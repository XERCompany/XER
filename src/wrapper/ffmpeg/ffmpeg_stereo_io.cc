#include "ffmpeg_stereo_io.h"
#include "ffmpeg_engine_bridge.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}

namespace XER::Bridge::FFmpeg {
namespace {
using Error = std::runtime_error;
void Check(int result, const char* action) {
    if (result >= 0) return;
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, message, sizeof(message));
    throw Error(std::string(action) + ": " + message);
}

struct Decoder {
    AVFormatContext* file = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVDictionary* options = nullptr;
    ~Decoder() {
        av_dict_free(&options);
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&codec);
        avformat_close_input(&file);
    }
};

struct Resampler {
    SwrContext* context = nullptr;
    ~Resampler() {
        swr_free(&context);
    }
    void Prepare(AVChannelLayout layout, AVSampleFormat format, int source_rate, int rate) {
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        Check(swr_alloc_set_opts2(&context, &stereo, AV_SAMPLE_FMT_FLT, rate, &layout, format,
                                  source_rate, 0, nullptr),
              "swr_alloc");
        Check(swr_init(context), "swr_init");
    }
};
}  // namespace

std::vector<float> ReadStereo(const std::string& filename, int rate, size_t max_frames,
                              const std::atomic_bool& cancel) {
    Decoder d;
    if (!d.packet || !d.frame || rate <= 0) throw Error("Invalid decoder state");
    av_dict_set(&d.options, "protocol_whitelist", "file", 0);
    av_dict_set(&d.options, "format_whitelist",
                "wav,flac,mp3,aac,ogg,mov,mp4,m4a,3gp,3g2,mj2,aiff,matroska,webm", 0);
    Check(avformat_open_input(&d.file, filename.c_str(), nullptr, &d.options),
          "avformat_open_input");
    Check(avformat_find_stream_info(d.file, nullptr), "stream info");
    const AVCodec* implementation = nullptr;
    int index = av_find_best_stream(d.file, AVMEDIA_TYPE_AUDIO, -1, -1, &implementation, 0);
    Check(index, "audio stream");
    d.codec = avcodec_alloc_context3(implementation);
    if (!d.codec) throw Error("Audio decoder allocation failed");
    Check(avcodec_parameters_to_context(d.codec, d.file->streams[index]->codecpar),
          "codec parameters");
    Check(avcodec_open2(d.codec, implementation, nullptr), "avcodec_open2");

    Resampler converter;
    int originalRate = 0, originalFormat = -1, originalChannels = 0;
    std::vector<float> samples;
    auto append = [&](const uint8_t** data, int count) {
        int capacity = swr_get_out_samples(converter.context, count);
        Check(capacity, "resample capacity");
        auto offset = samples.size();
        if (offset / 2 + capacity > max_frames + 4096)
            throw Error("Audio exceeds project duration or memory limit");
        samples.resize(offset + 2 * size_t(capacity));
        auto* output = reinterpret_cast<uint8_t*>(samples.data() + offset);
        int produced = swr_convert(converter.context, &output, capacity, data, count);
        Check(produced, "swr_convert");
        samples.resize(offset + 2 * size_t(produced));
        if (samples.size() / 2 > max_frames)
            throw Error("Audio exceeds project duration or memory limit");
        return produced;
    };
    auto decode = [&](const AVPacket* packet) {
        Check(avcodec_send_packet(d.codec, packet), "avcodec_send_packet");
        for (;;) {
            if (cancel) throw Error("Операция отменена");
            int status = avcodec_receive_frame(d.codec, d.frame);
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) break;
            Check(status, "avcodec_receive_frame");
            if (!converter.context) {
                originalRate = d.frame->sample_rate;
                originalFormat = d.frame->format;
                originalChannels = d.frame->ch_layout.nb_channels;
                converter.Prepare(d.frame->ch_layout, AVSampleFormat(d.frame->format),
                                  d.frame->sample_rate, rate);
            }
            if (originalRate != d.frame->sample_rate || originalFormat != d.frame->format ||
                originalChannels != d.frame->ch_layout.nb_channels)
                throw Error("Audio format changed during decoding");
            append(const_cast<const uint8_t**>(d.frame->extended_data), d.frame->nb_samples);
            av_frame_unref(d.frame);
        }
    };
    for (;;) {
        if (cancel) throw Error("Операция отменена");
        int status = av_read_frame(d.file, d.packet);
        if (status == AVERROR_EOF) break;
        Check(status, "av_read_frame");
        if (d.packet->stream_index == index) decode(d.packet);
        av_packet_unref(d.packet);
    }
    decode(nullptr);
    if (!converter.context) throw Error("No audio frames");
    while (append(nullptr, 0) > 0) {
    }
    return samples;
}

void WriteStereo(const std::string& filename, std::span<const float> samples, int input_rate,
                 int output_rate, int bits, bool flac, const std::atomic_bool& cancel) {
    if (samples.empty() || samples.size() % 2 || (bits != 16 && bits != 24) ||
        input_rate <= 0 || output_rate <= 0)
        throw Error("Invalid stereo format");
    EncodeAudioParams params;
    params.output_path = filename;
    params.channels = 2;
    params.sample_rate = output_rate;
    params.sample_format = bits == 16 ? "s16" : "s32";
    params.codec_name = flac ? "flac" : bits == 16 ? "pcm_s16le" : "pcm_s24le";
    Resampler converter;
    AVChannelLayout layout = AV_CHANNEL_LAYOUT_STEREO;
    converter.Prepare(layout, AV_SAMPLE_FMT_FLT, input_rate, output_rate);
    constexpr size_t block = 4096;
    const size_t frames = samples.size() / 2;
    // Fold a very short tail into the preceding chunk, then drain the resampler.
    const size_t chunks = std::max<size_t>(1, frames / block);
    auto provider = [&](size_t index, AudioFrameInfo* frame, std::string* error) {
        if (cancel) {
            *error = "Операция отменена";
            return false;
        }
        bool last = index + 1 == chunks;
        int count = int(last ? frames - index * block : block);
        int space = swr_get_out_samples(converter.context, count);
        if (space < 0) {
            *error = "Invalid converter capacity";
            return false;
        }
        space += 256;
        frame->channels = 2;
        frame->sample_format = "flt";
        frame->sample_rate = output_rate;
        frame->data.resize(size_t(space) * 8);
        auto* dst = frame->data.data();
        auto* src = reinterpret_cast<const uint8_t*>(samples.data() + index * block * 2);
        int written = swr_convert(converter.context, &dst, space, &src, count);
        if (written < 0) {
            *error = "Audio conversion failed";
            return false;
        }
        if (last) {
            dst += written * 8;
            int tail = swr_convert(converter.context, &dst, space - written, nullptr, 0);
            if (tail < 0) {
                *error = "Audio flush failed";
                return false;
            }
            written += tail;
        }
        frame->sample_count = written;
        frame->data.resize(size_t(written) * 8);
        frame->plane_sizes = {written * 8};
        return true;
    };
    std::string error;
    if (!EncodeAudioStream(params, chunks, provider, &error)) throw Error(error);
}
}  // namespace XER::Bridge::FFmpeg
