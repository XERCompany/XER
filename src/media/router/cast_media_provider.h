/**
 * CastMediaProvider — MediaRouteProvider implementing the Cast media
 * session flow on top of the Cast v2 channel (design doc: "Support the
 * Cast Chrome Sender SDK"; mirroring/flinging routes are negotiated
 * through xer.cast.channel/xer.cast.streaming).
 *
 * Session flow (public Cast protocol documentation):
 *   1. sender connects to the device (connection namespace, CONNECT)
 *   2. sender LAUNCHes the default media receiver app (receiver
 *      namespace) and receives its transport id in the STATUS answer
 *   3. sender connects to the app transport and LOADs the media URL
 *      (media namespace); PLAY/PAUSE/STOP are media-namespace commands
 *
 * The channel itself is injected so the session logic is testable
 * without a live device.
 */
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "media/router/cast_channel.h"
#include "media/router/media_route_provider.h"

namespace XER::Media {

// Injected channel: sends one CastMessage and returns the device's
// answer messages (synchronous model for the logic layer).
using CastChannelIO =
    std::function<std::vector<CastMessage>(const CastMessage& outbound)>;

struct MdnsService;  // see mdns.h — forward-declared for the glue below

// Maps one discovered mDNS service (design doc: xer.mdns) to a sink
// owned by this provider: friendly name from the TXT "fn" key, stable
// id from the instance name.
MediaSink CastSinkFromMdns(const std::string& instance,
                           const std::string& host, std::uint16_t port,
                           const std::string& friendly_name);

class CastMediaProvider final : public MediaRouteProvider {
public:
    explicit CastMediaProvider(CastChannelIO io);

    std::string name() const override { return "cast"; }

    std::vector<MediaSink> ListSinks(const MediaSource& source) override;
    std::unique_ptr<MediaRoute> CreateRoute(const MediaSource& source,
                                            const MediaSink& sink,
                                            std::string* error) override;
    bool TerminateRoute(RouteId route, std::string* error) override;
    bool RouteSendMessage(RouteId route, const std::string& message,
                          std::string* error) override;

    // JSON command builders (public Cast protocol shapes) — exposed for
    // testing and for the streaming layer.
    static std::string BuildConnectMessage();
    static std::string BuildLaunchMessage(const std::string& app_id,
                                          int request_id);
    static std::string BuildLoadMessage(const std::string& url,
                                        const std::string& content_type,
                                        int request_id);
    static std::string BuildMediaCommand(const char* type, int request_id,
                                         long media_session_id);

    // Extracts the first transport id (destination of the launched app)
    // from a receiver STATUS payload; empty when absent.
    static std::string TransportIdFromStatus(const std::string& json);

    // Typed media control (media namespace verbs, Cast docs). |position|
    // is seconds for SEEK. These build the JSON payload — send it
    // through the route or straight through the channel.
    static std::string BuildSeekCommand(double position_seconds,
                                        int request_id,
                                        long media_session_id);
    static std::string BuildPlayCommand(int request_id,
                                        long media_session_id);
    static std::string BuildPauseCommand(int request_id,
                                         long media_session_id);
    static std::string BuildStopCommand(int request_id,
                                        long media_session_id);
    static std::string BuildSetVolumeCommand(double level, bool muted,
                                             int request_id);

    // MEDIA_STATUS parsing: the receiver broadcasts status objects with
    // playerState/currentTime/mediaSessionId on the media namespace.
    struct MediaStatus {
        long media_session_id = 0;
        std::string player_state;      // IDLE/PLAYING/PAUSED/BUFFERING
        double current_time = 0.0;     // seconds
        double duration = 0.0;         // seconds, 0 when unknown
        double volume_level = 1.0;
        bool volume_muted = false;
    };
    // Parses the first media status object in a MEDIA_STATUS payload;
    // returns false when the payload carries no status entries.
    static bool ParseMediaStatus(const std::string& json,
                                 MediaStatus* out);

private:
    CastChannelIO io_;
    std::uint64_t next_id_ = 1;
    int next_request_id_ = 1;
};

}  // namespace XER::Media
