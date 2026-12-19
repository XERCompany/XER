#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include <cstdint>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

Json NamedItemsToJson(const std::vector<XER::Bridge::FFmpeg::NamedItem>& items) {
    Json out = Json::MakeArray();
    for (const auto& item : items) {
        Json j = Json::MakeObject();
        j["name"] = item.name;
        j["description"] = item.description;
        out.Push(std::move(j));
    }
    return out;
}

Json MetadataToJson(const std::vector<XER::Bridge::FFmpeg::MetadataEntry>& metadata) {
    Json out = Json::MakeObject();
    for (const auto& item : metadata) out[item.key] = item.value;
    return out;
}

Json MediaInfoToJson(const XER::Bridge::FFmpeg::MediaInfo& info) {
    Json out = Json::MakeObject();
    out["path"] = info.path;
    out["formatName"] = info.format_name;
    out["formatLongName"] = info.format_long_name;
    out["duration"] = info.duration;
    out["startTime"] = info.start_time;
    out["size"] = info.size;
    out["bitRate"] = info.bit_rate;
    out["streamCount"] = info.stream_count;
    out["metadata"] = MetadataToJson(info.metadata);
    Json streams = Json::MakeArray();
    for (const auto& stream : info.streams) {
        Json s = Json::MakeObject();
        s["index"] = stream.index;
        s["mediaType"] = stream.media_type;
        s["codecName"] = stream.codec_name;
        s["codecLongName"] = stream.codec_long_name;
        s["width"] = stream.width;
        s["height"] = stream.height;
        s["sampleRate"] = stream.sample_rate;
        s["channels"] = stream.channels;
        s["channelLayout"] = stream.channel_layout;
        s["sampleFormat"] = stream.sample_format;
        s["pixelFormat"] = stream.pixel_format;
        s["timeBaseNum"] = stream.time_base_num;
        s["timeBaseDen"] = stream.time_base_den;
        s["duration"] = stream.duration;
        s["startTime"] = stream.start_time;
        s["bitRate"] = stream.bit_rate;
        s["frameCount"] = stream.frame_count;
        s["language"] = stream.language;
        s["attachedPic"] = stream.attached_pic;
        s["metadata"] = MetadataToJson(stream.metadata);
        streams.Push(std::move(s));
    }
    out["streams"] = streams;
    return out;
}

Json InvokeMedia(const std::string& op, const Json& in) {
    namespace FF = XER::Bridge::FFmpeg;
    std::string error;
    if (op == "summary") return Success(FF::Summary());
    if (op == "configuration") return Success(FF::Configuration());
    if (op == "license") return Success(FF::License());
    if (op == "inputFormats") return Success(NamedItemsToJson(FF::InputFormats()));
    if (op == "outputFormats") return Success(NamedItemsToJson(FF::OutputFormats()));
    if (op == "bitstreamFilters") return Success(NamedItemsToJson(FF::BitstreamFilters()));
    if (op == "protocols") {
        Json out = Json::MakeArray();
        for (const auto& protocol : FF::Protocols()) {
            Json p = Json::MakeObject();
            p["name"] = protocol.name;
            p["input"] = protocol.input;
            p["output"] = protocol.output;
            out.Push(std::move(p));
        }
        return Success(out);
    }
    if (op == "codecs") {
        Json out = Json::MakeArray();
        for (const auto& codec : FF::Codecs()) {
            Json c = Json::MakeObject();
            c["name"] = codec.name;
            c["longName"] = codec.long_name;
            c["mediaType"] = codec.media_type;
            c["encoder"] = codec.encoder;
            c["decoder"] = codec.decoder;
            c["intraOnly"] = codec.intra_only;
            c["lossy"] = codec.lossy;
            c["lossless"] = codec.lossless;
            out.Push(std::move(c));
        }
        return Success(out);
    }
    if (op == "filters") {
        Json out = Json::MakeArray();
        for (const auto& filter : FF::Filters()) {
            Json f = Json::MakeObject();
            f["name"] = filter.name;
            f["description"] = filter.description;
            f["dynamicInputs"] = filter.dynamic_inputs;
            f["dynamicOutputs"] = filter.dynamic_outputs;
            f["timelineSupport"] = filter.timeline_support;
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "probe") {
        FF::MediaInfo info;
        if (!FF::ProbeMedia(StringAt(in, "path", StringAt(in, "inputPath")), &info, &error)) return Failure(error);
        return Success(MediaInfoToJson(info));
    }
    if (op == "readPackets") {
        std::vector<FF::PacketInfo> packets;
        if (!FF::ReadPackets(StringAt(in, "path", StringAt(in, "inputPath")),
                             static_cast<int>(NumberAt(in, "maxPackets", 256)), &packets, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& packet : packets) {
            Json p = Json::MakeObject();
            p["streamIndex"] = packet.stream_index;
            p["mediaType"] = packet.media_type;
            p["pts"] = packet.pts;
            p["dts"] = packet.dts;
            p["duration"] = packet.duration;
            p["pos"] = packet.pos;
            p["size"] = packet.size;
            p["keyFrame"] = packet.key_frame;
            p["corrupt"] = packet.corrupt;
            out.Push(std::move(p));
        }
        return Success(out);
    }
    if (op == "decodeVideo") {
        std::vector<FF::VideoFrameInfo> frames;
        if (!FF::DecodeVideoFrames(StringAt(in, "path", StringAt(in, "inputPath")),
                                   static_cast<int>(NumberAt(in, "streamIndex", -1)),
                                   static_cast<int>(NumberAt(in, "maxFrames", 1)), &frames, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& frame : frames) {
            Json f = Json::MakeObject();
            f["streamIndex"] = frame.stream_index;
            f["width"] = frame.width;
            f["height"] = frame.height;
            f["pixelFormat"] = frame.pixel_format;
            f["pictureType"] = frame.picture_type;
            f["pts"] = frame.pts;
            f["duration"] = frame.duration;
            f["keyFrame"] = frame.key_frame;
            if (BoolAt(in, "includeData")) f["dataBase64"] = BytesToBase64(frame.data);
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "decodeAudio") {
        std::vector<FF::AudioFrameInfo> frames;
        if (!FF::DecodeAudioFrames(StringAt(in, "path", StringAt(in, "inputPath")),
                                   static_cast<int>(NumberAt(in, "streamIndex", -1)),
                                   static_cast<int>(NumberAt(in, "maxFrames", 1)), &frames, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& frame : frames) {
            Json f = Json::MakeObject();
            f["streamIndex"] = frame.stream_index;
            f["sampleRate"] = frame.sample_rate;
            f["channels"] = frame.channels;
            f["channelLayout"] = frame.channel_layout;
            f["sampleCount"] = frame.sample_count;
            f["planar"] = frame.planar;
            f["sampleFormat"] = frame.sample_format;
            f["pts"] = frame.pts;
            if (BoolAt(in, "includeData")) f["dataBase64"] = BytesToBase64(frame.data);
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "remux") {
        if (!FF::RemuxCopy(StringAt(in, "inputPath"), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "transcode") {
        FF::TranscodingParams params;
        params.input_path = StringAt(in, "inputPath");
        params.output_path = StringAt(in, "outputPath");
        params.video_codec = StringAt(in, "videoCodec");
        params.audio_codec = StringAt(in, "audioCodec");
        params.video_bitrate = static_cast<int>(NumberAt(in, "videoBitrate"));
        params.audio_bitrate = static_cast<int>(NumberAt(in, "audioBitrate"));
        params.width = static_cast<int>(NumberAt(in, "width"));
        params.height = static_cast<int>(NumberAt(in, "height"));
        params.sample_rate = static_cast<int>(NumberAt(in, "sampleRate"));
        params.channels = static_cast<int>(NumberAt(in, "channels"));
        if (!FF::Transcode(params, &error)) return Failure(error);
        return Success(true);
    }
    if (op == "filterGraph") {
        if (!FF::RunFilterGraph(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "filterGraph"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "extractStream") {
        if (!FF::ExtractStream(StringAt(in, "inputPath"), static_cast<int>(NumberAt(in, "streamIndex")), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "imageToJpeg") {
        if (!FF::ImageToJpeg(StringAt(in, "inputPath"), StringAt(in, "outputPath"), static_cast<int>(NumberAt(in, "maxSize")), &error)) return Failure(error);
        return Success(true);
    }
    return Failure("unknown media operation: " + op);
}

}  // namespace XER::Jni
