#include "wrapper/ffmpeg/ffmpeg_coded_packet_reader.h"

#if defined(ENGINE_HAS_FFMPEG_BRIDGE)

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace XER::Bridge::FFmpeg {

struct CodedPacketReader::Impl {
    AVFormatContext* fmt = nullptr;
    int video_stream = -1;
    int audio_stream = -1;
    AVRational video_tb{0, 1};
    AVRational audio_tb{0, 1};
};

namespace {

std::int64_t ToMs(std::int64_t ts, AVRational tb) {
    if (ts == AV_NOPTS_VALUE || tb.num == 0) return 0;
    return av_rescale_q(ts, tb, {1, 1000});
}

}  // namespace

CodedPacketReader::CodedPacketReader() : impl_(new Impl) {}
CodedPacketReader::~CodedPacketReader() {
    Close();
    delete impl_;
}

void CodedPacketReader::Close() {
    if (impl_->fmt) {
        avformat_close_input(&impl_->fmt);
        impl_->fmt = nullptr;
    }
    impl_->video_stream = -1;
    impl_->audio_stream = -1;
    config_ = CodedStreamConfig{};
}

bool CodedPacketReader::IsOpen() const { return impl_->fmt != nullptr; }

bool CodedPacketReader::Open(const std::string& path, std::string* error) {
    Close();
    if (avformat_open_input(&impl_->fmt, path.c_str(), nullptr, nullptr) < 0) {
        if (error) *error = "avformat_open_input failed: " + path;
        return false;
    }
    if (avformat_find_stream_info(impl_->fmt, nullptr) < 0) {
        if (error) *error = "avformat_find_stream_info failed";
        Close();
        return false;
    }

    for (unsigned i = 0; i < impl_->fmt->nb_streams; ++i) {
        AVStream* st = impl_->fmt->streams[i];
        const auto type = st->codecpar->codec_type;
        if (type == AVMEDIA_TYPE_VIDEO && impl_->video_stream < 0) {
            impl_->video_stream = static_cast<int>(i);
            impl_->video_tb = st->time_base;
            config_.width = st->codecpar->width;
            config_.height = st->codecpar->height;
            config_.fps = av_q2d(st->avg_frame_rate);
            if (config_.fps <= 0) config_.fps = 25;
            if (st->codecpar->extradata && st->codecpar->extradata_size > 0)
                config_.video_extradata.assign(
                    st->codecpar->extradata,
                    st->codecpar->extradata + st->codecpar->extradata_size);
            switch (st->codecpar->codec_id) {
                case AV_CODEC_ID_H264: config_.video_codec = 7; break;
                case AV_CODEC_ID_HEVC:
                    config_.video_codec = 7;
                    config_.video_is_h265 = true;
                    break;
                case AV_CODEC_ID_AV1: config_.video_codec = 12; break;
                case AV_CODEC_ID_VP9: config_.video_codec = 13; break;
                default: config_.video_codec = 0; break;
            }
        } else if (type == AVMEDIA_TYPE_AUDIO && impl_->audio_stream < 0) {
            impl_->audio_stream = static_cast<int>(i);
            impl_->audio_tb = st->time_base;
            config_.sample_rate = st->codecpar->sample_rate;
            config_.channels = st->codecpar->ch_layout.nb_channels;
            if (st->codecpar->extradata && st->codecpar->extradata_size > 0)
                config_.audio_extradata.assign(
                    st->codecpar->extradata,
                    st->codecpar->extradata + st->codecpar->extradata_size);
            config_.audio_codec =
                st->codecpar->codec_id == AV_CODEC_ID_AAC ? 10
                : st->codecpar->codec_id == AV_CODEC_ID_MP3 ? 2
                                                            : 0;
        }
    }
    if (impl_->video_stream < 0 && impl_->audio_stream < 0) {
        if (error) *error = "no audio/video streams";
        Close();
        return false;
    }
    if (impl_->fmt->duration != AV_NOPTS_VALUE)
        config_.duration_seconds =
            static_cast<double>(impl_->fmt->duration) / AV_TIME_BASE;
    return true;
}

bool CodedPacketReader::ReadNext(CodedPacket* packet, std::string* error) {
    if (!impl_->fmt) {
        if (error) *error = "not open";
        return false;
    }
    AVPacket* pkt = av_packet_alloc();
    const int rc = av_read_frame(impl_->fmt, pkt);
    if (rc < 0) {
        av_packet_free(&pkt);
        if (rc != AVERROR_EOF && error) *error = "av_read_frame failed";
        return false;
    }

    if (pkt->stream_index == impl_->video_stream) {
        packet->type = CodedPacket::Type::kVideo;
        packet->pts_ms = ToMs(pkt->pts, impl_->video_tb);
        packet->dts_ms = ToMs(pkt->dts, impl_->video_tb);
    } else if (pkt->stream_index == impl_->audio_stream) {
        packet->type = CodedPacket::Type::kAudio;
        packet->pts_ms = ToMs(pkt->pts, impl_->audio_tb);
        packet->dts_ms = ToMs(pkt->dts, impl_->audio_tb);
    } else {
        packet->type = CodedPacket::Type::kOther;
    }
    packet->keyframe = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
    packet->payload.assign(pkt->data, pkt->data + pkt->size);
    av_packet_free(&pkt);
    return true;
}

}  // namespace XER::Bridge::FFmpeg

#else  // !ENGINE_HAS_FFMPEG_BRIDGE — stub surface, same contract as the
       // bridge stubs: object compiles, calls report unavailability.

namespace XER::Bridge::FFmpeg {

struct CodedPacketReader::Impl {};

CodedPacketReader::CodedPacketReader() : impl_(new Impl) {}
CodedPacketReader::~CodedPacketReader() { delete impl_; }
void CodedPacketReader::Close() {}
bool CodedPacketReader::IsOpen() const { return false; }
bool CodedPacketReader::Open(const std::string&, std::string* error) {
    if (error) *error = "ffmpeg bridge unavailable";
    return false;
}
bool CodedPacketReader::ReadNext(CodedPacket*, std::string* error) {
    if (error) *error = "ffmpeg bridge unavailable";
    return false;
}

}  // namespace XER::Bridge::FFmpeg

#endif
