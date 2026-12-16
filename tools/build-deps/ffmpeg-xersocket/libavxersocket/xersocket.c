/*
 * XER ServerAudio socket bridge — implementation.
 *
 * Minimal TCP client speaking the ServerAudio line protocol. Binary
 * payloads (f32 LE interleaved sample buffers) travel right after their
 * header line — the server reads exactly the announced byte count.
 *
 * This file is part of FFmpeg (XER build).
 */

#include "xersocket.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define XER_SOCK_WINSOCK 1
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#define XER_SOCK_WINSOCK 0
#include <errno.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "libavutil/log.h"

struct XerSocket {
#if XER_SOCK_WINSOCK
    SOCKET fd;
#else
    int fd;
#endif
    char pending[4096];
    size_t pending_len;
};

static void errset(char *errbuf, int errbuf_size, const char *fmt, ...)
{
    va_list ap;
    if (!errbuf || errbuf_size <= 0)
        return;
    va_start(ap, fmt);
    vsnprintf(errbuf, errbuf_size, fmt, ap);
    va_end(ap);
}

#if XER_SOCK_WINSOCK
static int sock_init(void)
{
    static int done = 0;
    WSADATA wsa;
    if (done)
        return 0;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return -1;
    done = 1;
    return 0;
}
#define sock_close(fd) closesocket(fd)
#define SOCK_INVALID   INVALID_SOCKET
#else
static int sock_init(void) { return 0; }
#define sock_close(fd) close(fd)
#define SOCK_INVALID   (-1)
#endif

static int sock_write_all(XerSocket *s, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len > 0) {
#if XER_SOCK_WINSOCK
        int n = send(s->fd, (const char *)p, (int)len, 0);
#else
        ssize_t n = send(s->fd, p, len, 0);
#endif
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int sock_read_more(XerSocket *s)
{
#if XER_SOCK_WINSOCK
    int n;
#else
    ssize_t n;
#endif
    if (s->pending_len >= sizeof(s->pending))
        return -2; /* protocol garbage */
#if XER_SOCK_WINSOCK
    n = recv(s->fd, s->pending + s->pending_len,
             (int)(sizeof(s->pending) - s->pending_len), 0);
#else
    n = recv(s->fd, s->pending + s->pending_len,
             sizeof(s->pending) - s->pending_len, 0);
#endif
    if (n <= 0)
        return -1;
    s->pending_len += (size_t)n;
    return 0;
}

/* Read one '\n'-terminated reply line (binary payload kept in pending). */
static int sock_read_line(XerSocket *s, char *out, size_t out_size)
{
    for (;;) {
        char *nl = memchr(s->pending, '\n', s->pending_len);
        if (nl) {
            size_t n = (size_t)(nl - s->pending);
            size_t take = n < out_size - 1 ? n : out_size - 1;
            memcpy(out, s->pending, take);
            out[take] = 0;
            /* strip trailing CR if present */
            if (take > 0 && out[take - 1] == '\r')
                out[--take] = 0;
            memmove(s->pending, nl + 1, s->pending_len - n - 1);
            s->pending_len -= n + 1;
            return 0;
        }
        if (sock_read_more(s) < 0)
            return -1;
    }
}

/* Read exactly len bytes (may span multiple recv calls). */
static int sock_read_exact(XerSocket *s, uint8_t *out, size_t len)
{
    while (len > 0) {
        size_t take = s->pending_len < len ? s->pending_len : len;
        memcpy(out, s->pending, take);
        memmove(s->pending, s->pending + take, s->pending_len - take);
        s->pending_len -= take;
        out += take;
        len -= take;
        if (len > 0 && sock_read_more(s) < 0)
            return -1;
    }
    return 0;
}

static int send_line(XerSocket *s, const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n <= 0 || n >= (int)sizeof(line) - 1)
        return -1; /* formatting failed or command exceeds the line buffer */
    line[n] = '\n';
    return sock_write_all(s, line, (size_t)n + 1);
}

XerSocket *av_xersocket_connect(const char *host, int port,
                                char *errbuf, int errbuf_size)
{
    char port_str[16], line[256];
    struct addrinfo hints, *res = NULL;
    XerSocket *s;

    if (sock_init() < 0) {
        errset(errbuf, errbuf_size, "socket init failed");
        return NULL;
    }
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(port_str, sizeof(port_str), "%d", port);
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        errset(errbuf, errbuf_size, "cannot resolve %s:%d", host, port);
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    if (!s) {
        freeaddrinfo(res);
        errset(errbuf, errbuf_size, "out of memory");
        return NULL;
    }
    s->fd = SOCK_INVALID;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        s->fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s->fd == SOCK_INVALID)
            continue;
        if (connect(s->fd, ai->ai_addr, (int)ai->ai_addrlen) == 0)
            break;
        sock_close(s->fd);
        s->fd = SOCK_INVALID;
    }
    freeaddrinfo(res);
    if (s->fd == SOCK_INVALID) {
        errset(errbuf, errbuf_size, "connect %s:%d failed", host, port);
        free(s);
        return NULL;
    }
    /* greeting line: "OK ServerAudio ready" */
    if (sock_read_line(s, line, sizeof(line)) < 0 || strncmp(line, "OK ", 3)) {
        errset(errbuf, errbuf_size, "bad greeting from %s:%d", host, port);
        av_xersocket_close(&s);
        return NULL;
    }
    return s;
}

void av_xersocket_close(XerSocket **ctx)
{
    if (!ctx || !*ctx)
        return;
    if ((*ctx)->fd != SOCK_INVALID)
        sock_close((*ctx)->fd);
    free(*ctx);
    *ctx = NULL;
}

int av_xersocket_push_f32(XerSocket *ctx, const float *interleaved,
                          int64_t frames, int channels, int sample_rate,
                          char *clip_id, int clip_id_size,
                          char *errbuf, int errbuf_size)
{
    char reply[256];
    int64_t nbytes = frames * channels * (int64_t)sizeof(float);

    if (send_line(ctx, "push %d %d %" PRId64, sample_rate, channels, frames) < 0 ||
        sock_write_all(ctx, interleaved, (size_t)nbytes) < 0 ||
        sock_read_line(ctx, reply, sizeof(reply)) < 0) {
        errset(errbuf, errbuf_size, "push failed");
        return -1;
    }
    if (strncmp(reply, "OK ", 3) || strlen(reply + 3) >= (size_t)clip_id_size) {
        errset(errbuf, errbuf_size, "push rejected: %s", reply);
        return -1;
    }
    strcpy(clip_id, reply + 3);
    return 0;
}

static int simple_cmd(XerSocket *ctx, const char *prefix, const char *reply_tag,
                      const char *cmd, const char *clip_id, const char *extra,
                      char *reply, size_t reply_size,
                      char *errbuf, int errbuf_size)
{
    if (send_line(ctx, "%s %s%s%s", cmd, clip_id,
                extra ? " " : "", extra ? extra : "") < 0 ||
        sock_read_line(ctx, reply, reply_size) < 0) {
        errset(errbuf, errbuf_size, "%s %s failed", cmd, clip_id);
        return -1;
    }
    if (strncmp(reply, reply_tag, strlen(reply_tag))) {
        errset(errbuf, errbuf_size, "%s %s rejected: %s", cmd, clip_id, reply);
        return -1;
    }
    (void)prefix;
    return 0;
}

int av_xersocket_apply_fx(XerSocket *ctx, const char *clip_id,
                          const char *effect, const char *params,
                          char *errbuf, int errbuf_size)
{
    char reply[256], spec[768];
    if (params && *params)
        snprintf(spec, sizeof(spec), "%s %s", effect, params);
    else
        snprintf(spec, sizeof(spec), "%s", effect);
    return simple_cmd(ctx, NULL, "OK ", "apply", clip_id, spec,
                      reply, sizeof(reply), errbuf, errbuf_size);
}

int av_xersocket_convert_bitrate(XerSocket *ctx, const char *clip_id,
                                 int bitrate_kbps,
                                 char *errbuf, int errbuf_size)
{
    char reply[256], spec[32];
    snprintf(spec, sizeof(spec), "%d", bitrate_kbps);
    return simple_cmd(ctx, NULL, "OK ", "convert", clip_id, spec,
                      reply, sizeof(reply), errbuf, errbuf_size);
}

int av_xersocket_query(XerSocket *ctx, const char *cmd,
                       char *reply, int reply_size,
                       char *errbuf, int errbuf_size)
{
    if (!reply || reply_size <= 0)
        return -1;
    reply[0] = 0;
    if (send_line(ctx, "%s", cmd) < 0 ||
        sock_read_line(ctx, reply, (size_t)reply_size) < 0) {
        errset(errbuf, errbuf_size, "query '%s' failed", cmd);
        return -1;
    }
    if (strncmp(reply, "OK", 2)) {
        errset(errbuf, errbuf_size, "query '%s' rejected: %s", cmd, reply);
        return -1;
    }
    return 0;
}

int av_xersocket_load_script(XerSocket *ctx, const char *name,
                             const void *source, int64_t source_size,
                             char *errbuf, int errbuf_size)
{
    char reply[256];
    if (send_line(ctx, "loadscript %s %" PRId64, name, source_size) < 0 ||
        sock_write_all(ctx, source, (size_t)source_size) < 0 ||
        sock_read_line(ctx, reply, sizeof(reply)) < 0) {
        errset(errbuf, errbuf_size, "loadscript %s failed", name);
        return -1;
    }
    if (strncmp(reply, "OK ", 3)) {
        errset(errbuf, errbuf_size, "loadscript %s rejected: %s", name, reply);
        return -1;
    }
    return 0;
}

int av_xersocket_pipe_begin(XerSocket *ctx, int sample_rate, int channels,
                            char *clip_id, int clip_id_size,
                            char *errbuf, int errbuf_size)
{
    char reply[256];
    if (send_line(ctx, "pipebegin %d %d", sample_rate, channels) < 0 ||
        sock_read_line(ctx, reply, sizeof(reply)) < 0) {
        errset(errbuf, errbuf_size, "pipebegin failed");
        return -1;
    }
    if (strncmp(reply, "OK ", 3) ||
        strlen(reply + 3) >= (size_t)clip_id_size) {
        errset(errbuf, errbuf_size, "pipebegin rejected: %s", reply);
        return -1;
    }
    strcpy(clip_id, reply + 3);
    return 0;
}

int av_xersocket_pipe_chunk(XerSocket *ctx, const char *clip_id,
                            const float *interleaved, int64_t frames,
                            int channels,
                            char *errbuf, int errbuf_size)
{
    char reply[256];
    int64_t nbytes = frames * channels * (int64_t)sizeof(float);
    if (send_line(ctx, "pipechunk %s %" PRId64, clip_id, frames) < 0 ||
        sock_write_all(ctx, interleaved, (size_t)nbytes) < 0 ||
        sock_read_line(ctx, reply, sizeof(reply)) < 0) {
        errset(errbuf, errbuf_size, "pipechunk %s failed", clip_id);
        return -1;
    }
    if (strncmp(reply, "OK", 2)) {
        errset(errbuf, errbuf_size, "pipechunk %s rejected: %s",
               clip_id, reply);
        return -1;
    }
    return 0;
}

int av_xersocket_pipe_end(XerSocket *ctx, const char *clip_id,
                          char *errbuf, int errbuf_size)
{
    char reply[256];
    return simple_cmd(ctx, NULL, "OK ", "pipeend", clip_id, NULL,
                      reply, sizeof(reply), errbuf, errbuf_size);
}

int av_xersocket_postprocess(XerSocket *ctx, const char *clip_id,
                             char *errbuf, int errbuf_size)
{
    char reply[256];
    return simple_cmd(ctx, NULL, "OK ", "postprocess", clip_id, NULL,
                      reply, sizeof(reply), errbuf, errbuf_size);
}

int av_xersocket_analyze(XerSocket *ctx, const char *clip_id,
                         double *peak, double *rms,
                         char *errbuf, int errbuf_size)
{
    char reply[256], *p;
    int ret = simple_cmd(ctx, NULL, "OK ", "analyze", clip_id, NULL,
                         reply, sizeof(reply), errbuf, errbuf_size);
    if (ret < 0)
        return ret;
    if ((p = strstr(reply, "peak=")))
        *peak = strtod(p + 5, NULL);
    if ((p = strstr(reply, "rms=")))
        *rms = strtod(p + 4, NULL);
    av_log(NULL, AV_LOG_INFO, "xersocket: %s\n", reply);
    return 0;
}

int av_xersocket_pull_f32(XerSocket *ctx, const char *clip_id,
                          float **interleaved, int64_t *frames,
                          int *channels, int *sample_rate,
                          char *errbuf, int errbuf_size)
{
    char reply[256];
    float *buf;
    int64_t nbytes;

    if (send_line(ctx, "pull %s", clip_id) < 0 ||
        sock_read_line(ctx, reply, sizeof(reply)) < 0) {
        errset(errbuf, errbuf_size, "pull %s failed", clip_id);
        return -1;
    }
    if (sscanf(reply, "OKBIN %d %d %" SCNd64, sample_rate, channels, frames) != 3) {
        errset(errbuf, errbuf_size, "pull %s rejected: %s", clip_id, reply);
        return -1;
    }
    nbytes = *frames * (int64_t)*channels * (int64_t)sizeof(float);
    buf = malloc((size_t)nbytes);
    if (!buf) {
        errset(errbuf, errbuf_size, "pull %s: out of memory", clip_id);
        return -1;
    }
    if (sock_read_exact(ctx, (uint8_t *)buf, (size_t)nbytes) < 0) {
        free(buf);
        errset(errbuf, errbuf_size, "pull %s: truncated payload", clip_id);
        return -1;
    }
    *interleaved = buf;
    return 0;
}
