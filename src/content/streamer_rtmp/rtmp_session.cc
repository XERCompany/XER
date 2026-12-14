#include "content/streamer_rtmp/rtmp_session.h"

namespace XER::Content::StreamerRtmp {

RtmpUrl ParseRtmpUrl(const std::string& url) {
    RtmpUrl out;
    // rtmps:// is RTMP over TLS (spec chapter 4); default port 443.
    std::string prefix = "rtmp://";
    if (url.rfind("rtmps://", 0) == 0) {
        prefix = "rtmps://";
        out.tls = true;
        out.port = 443;
    } else if (url.rfind(prefix, 0) != 0) {
        return out;
    }
    std::string rest = url.substr(prefix.size());
    const auto slash = rest.find('/');
    if (slash == std::string::npos) return out;
    std::string authority = rest.substr(0, slash);
    rest = rest.substr(slash + 1);
    const auto colon = authority.find(':');
    if (colon != std::string::npos) {
        out.port = static_cast<std::uint16_t>(
            std::stoi(authority.substr(colon + 1)));
        authority = authority.substr(0, colon);
    }
    out.host = authority;
    const auto slash2 = rest.find('/');
    if (slash2 != std::string::npos) {
        out.app = rest.substr(0, slash2);
        out.stream_key = rest.substr(slash2 + 1);
    } else {
        out.app = rest;
    }
    out.valid = !out.host.empty() && !out.app.empty();
    return out;
}

RtmpSession::RtmpSession(RtmpTransport* transport)
    : transport_(transport) {}

bool RtmpSession::ConnectPublish(const RtmpUrl& url, std::string* error) {
    if (!transport_) {
        if (error) *error = "no transport";
        return false;
    }

    // ---- handshake (spec 5.2) ----
    const auto c0c1 = BuildHandshakeC0C1();
    if (!transport_->WriteAll(c0c1.bytes.data(), c0c1.bytes.size(), error))
        return false;
    // S0 S1 S2 = 1 + 1536 + 1536 bytes.
    std::vector<std::uint8_t> s;
    if (!transport_->ReadExact(&s, 1 + 2 * kRtmpHandshakeSize, error))
        return false;
    if (!ValidateS0(s)) {
        if (error) *error = "bad server version byte";
        return false;
    }
    const std::vector<std::uint8_t> s1(s.begin() + 1,
                                       s.begin() + 1 + kRtmpHandshakeSize);
    const auto c2 = BuildHandshakeC2(s1);
    if (!transport_->WriteAll(c2.data(), c2.size(), error)) return false;

    // Outbound chunk size negotiation (spec 5.4.1): the protocol
    // default is 128 bytes — every video packet would fragment into
    // dozens of chunks, multiplying header overhead. 4096 is the
    // de-facto ingest value (OBS/ffmpeg both use it).
    {
        RtmpMessage scs;
        scs.type = static_cast<std::uint8_t>(RtmpMessageType::kSetChunkSize);
        scs.chunk_stream_id = 2;
        scs.stream_id = 0;
        const std::uint32_t size = 4096;
        scs.payload = {static_cast<std::uint8_t>(size >> 24),
                       static_cast<std::uint8_t>(size >> 16),
                       static_cast<std::uint8_t>(size >> 8),
                       static_cast<std::uint8_t>(size)};
        std::vector<std::uint8_t> bytes;
        writer_.WriteMessage(scs, &bytes);
        if (!transport_->WriteAll(bytes.data(), bytes.size(), error))
            return false;
        writer_.SetChunkSize(size);
    }

    // ---- connect(app) ----
    std::map<std::string, Amf0Value> props;
    props["app"] = Amf0Value::String(url.app);
    props["type"] = Amf0Value::String("nonprivate");
    props["flashVer"] = Amf0Value::String("FMLE/3.0 XER");
    props["tcUrl"] = Amf0Value::String(
        "rtmp://" + url.host + "/" + url.app);
    if (!SendCommand("connect", 1, {Amf0Value::Object(props)}, error))
        return false;
    if (!PumpUntilCommandResult(1, error)) return false;

    // ---- createStream ----
    if (!SendCommand("createStream", 2, {Amf0Value::Null()}, error))
        return false;
    if (!PumpUntilCommandResult(2, error)) return false;

    // ---- publish(streamKey) on the new message stream ----
    {
        RtmpMessage msg;
        msg.type = static_cast<std::uint8_t>(RtmpMessageType::kCommandAmf0);
        msg.chunk_stream_id = 8;
        msg.stream_id = publish_stream_id_;
        EncodeAmf0(Amf0Value::String("publish"), &msg.payload);
        EncodeAmf0(Amf0Value::Number(0), &msg.payload);
        EncodeAmf0(Amf0Value::Null(), &msg.payload);
        EncodeAmf0(Amf0Value::String(url.stream_key), &msg.payload);
        EncodeAmf0(Amf0Value::String("live"), &msg.payload);
        std::vector<std::uint8_t> bytes;
        writer_.WriteMessage(msg, &bytes);
        if (!transport_->WriteAll(bytes.data(), bytes.size(), error))
            return false;
    }

    // Publish confirmation: ingest servers reject bad stream keys /
    // unauthorized publishes ONLY via onStatus on the publish stream —
    // without reading it, failures would surface as silent media loss.
    for (int guard = 0; guard < 8192; ++guard) {
        std::vector<std::uint8_t> bytes;
        if (!transport_->ReadExact(&bytes, 1, error)) return false;
        const auto msgs = reader_.Feed(bytes.data(), bytes.size());
        for (const auto& msg : msgs) {
            if (!HandleControlMessage(msg, error)) return false;
            if (msg.type !=
                static_cast<std::uint8_t>(RtmpMessageType::kCommandAmf0))
                continue;
            std::size_t pos = 0;
            Amf0Value name;
            if (!DecodeAmf0(msg.payload, &pos, &name)) continue;
            if (name.type != Amf0Value::Type::kString ||
                name.string != "onStatus")
                continue;
            // onStatus, txn 0, null, info object with "code".
            Amf0Value txn, nullv, info;
            if (!DecodeAmf0(msg.payload, &pos, &txn)) continue;
            if (!DecodeAmf0(msg.payload, &pos, &nullv)) continue;
            if (!DecodeAmf0(msg.payload, &pos, &info)) continue;
            const auto it = info.object.find("code");
            if (it == info.object.end()) continue;
            const std::string& code = it->second.string;
            if (code == "NetStream.Publish.Start") {
                connected_ = true;
                return true;
            }
            if (code.find("Failed") != std::string::npos ||
                code.find("Rejected") != std::string::npos ||
                code.find("BadAuth") != std::string::npos) {
                if (error) *error = "publish rejected: " + code;
                return false;
            }
        }
    }
    if (error) *error = "no publish onStatus within read budget";
    return false;
}

bool RtmpSession::SendCommand(const std::string& name, double transaction_id,
                              const std::vector<Amf0Value>& extra,
                              std::string* error) {
    RtmpMessage msg;
    msg.type = static_cast<std::uint8_t>(RtmpMessageType::kCommandAmf0);
    msg.chunk_stream_id = 3;
    msg.stream_id = 0;
    EncodeAmf0(Amf0Value::String(name), &msg.payload);
    EncodeAmf0(Amf0Value::Number(transaction_id), &msg.payload);
    for (const auto& v : extra) EncodeAmf0(v, &msg.payload);
    std::vector<std::uint8_t> bytes;
    writer_.WriteMessage(msg, &bytes);
    return transport_->WriteAll(bytes.data(), bytes.size(), error);
}

bool RtmpSession::HandleControlMessage(const RtmpMessage& msg,
                                       std::string* /*error*/) {
    const auto type = static_cast<RtmpMessageType>(msg.type);
    if (type == RtmpMessageType::kSetChunkSize && msg.payload.size() >= 4) {
        const std::uint32_t size =
            (static_cast<std::uint32_t>(msg.payload[0]) << 24) |
            (static_cast<std::uint32_t>(msg.payload[1]) << 16) |
            (static_cast<std::uint32_t>(msg.payload[2]) << 8) |
            static_cast<std::uint32_t>(msg.payload[3]);
        reader_.SetChunkSize(size);
        return true;
    }
    if (type == RtmpMessageType::kUserControl && msg.payload.size() >= 6) {
        // User control events (spec 7.4): event type is the first
        // 2 bytes. Ping request (6) MUST be answered with ping
        // response (7) carrying the same timestamp — servers drop
        // unresponsive clients.
        const std::uint16_t event = static_cast<std::uint16_t>(
            (msg.payload[0] << 8) | msg.payload[1]);
        if (event == 6) {
            RtmpMessage pong;
            pong.type = msg.type;
            pong.chunk_stream_id = 2;
            pong.stream_id = 0;
            pong.payload = {0, 7, msg.payload[2], msg.payload[3],
                            msg.payload[4], msg.payload[5]};
            std::vector<std::uint8_t> bytes;
            writer_.WriteMessage(pong, &bytes);
            std::string pong_error;
            transport_->WriteAll(bytes.data(), bytes.size(), &pong_error);
        }
    }
    return true;
}

bool RtmpSession::PumpUntilCommandResult(double want_transaction,
                                         std::string* error) {
    // Read chunks until the server's _result for our transaction id
    // arrives. Control messages (chunk size, bandwidth) are applied.
    // Byte-at-a-time feeding: control-plane traffic is a few hundred
    // bytes, and the incremental reader never blocks waiting for the
    // rest of a fixed-size read (a larger ReadExact would deadlock once
    // the server stops sending after its result message).
    for (int guard = 0; guard < 8192; ++guard) {
        std::vector<std::uint8_t> bytes;
        if (!transport_->ReadExact(&bytes, 1, error)) return false;
        const auto msgs = reader_.Feed(bytes.data(), bytes.size());
        for (const auto& msg : msgs) {
            if (!HandleControlMessage(msg, error)) return false;
            if (msg.type !=
                static_cast<std::uint8_t>(RtmpMessageType::kCommandAmf0))
                continue;
            std::size_t pos = 0;
            Amf0Value name, txn;
            if (!DecodeAmf0(msg.payload, &pos, &name)) continue;
            if (!DecodeAmf0(msg.payload, &pos, &txn)) continue;
            if (name.type == Amf0Value::Type::kString &&
                (name.string == "_result" || name.string == "_error" ||
                 name.string == "onStatus") &&
                txn.type == Amf0Value::Type::kNumber &&
                txn.number == want_transaction) {
                if (name.string == "_error") {
                    if (error) *error = "server returned _error";
                    return false;
                }
                return true;
            }
        }
    }
    if (error) *error = "no command result within read budget";
    return false;
}

bool RtmpSession::SendMedia(const RtmpMessage& msg, std::string* error) {
    if (!connected_) {
        if (error) *error = "not connected";
        return false;
    }
    RtmpMessage copy = msg;
    copy.stream_id = publish_stream_id_;
    std::vector<std::uint8_t> bytes;
    writer_.WriteMessage(copy, &bytes);
    return transport_->WriteAll(bytes.data(), bytes.size(), error);
}

bool RtmpSession::SendMetadata(double width, double height, double fps,
                               std::string* error) {
    std::map<std::string, Amf0Value> meta;
    meta["width"] = Amf0Value::Number(width);
    meta["height"] = Amf0Value::Number(height);
    meta["framerate"] = Amf0Value::Number(fps);
    meta["videocodecid"] = Amf0Value::Number(video_codec_);
    meta["audiocodecid"] = Amf0Value::Number(audio_codec_);
    // Extended info players read: duration for the seek bar, audio
    // params for the stream info panel (0/unknown omitted).
    if (duration_seconds_ > 0.0)
        meta["duration"] = Amf0Value::Number(duration_seconds_);
    if (audio_sample_rate_ > 0)
        meta["audiosamplerate"] = Amf0Value::Number(audio_sample_rate_);
    if (audio_channels_ > 0)
        meta["audiochannels"] = Amf0Value::Number(audio_channels_);

    RtmpMessage msg;
    msg.type = static_cast<std::uint8_t>(RtmpMessageType::kDataAmf0);
    msg.chunk_stream_id = 4;
    msg.stream_id = publish_stream_id_;
    EncodeAmf0(Amf0Value::String("@setDataFrame"), &msg.payload);
    EncodeAmf0(Amf0Value::String("onMetaData"), &msg.payload);
    EncodeAmf0(Amf0Value::EcmaArray(meta), &msg.payload);
    std::vector<std::uint8_t> bytes;
    writer_.WriteMessage(msg, &bytes);
    return transport_->WriteAll(bytes.data(), bytes.size(), error);
}

}  // namespace XER::Content::StreamerRtmp
