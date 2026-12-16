/*
 * XER ServerAudio socket bridge — public API of libavxersocket.
 *
 * Talks the ServerAudio (tools/ServerAudio) line protocol plus its binary
 * buffer commands:
 *   push <rate> <channels> <frames>\n<le-f32 bytes> -> OK <id>
 *   apply <id> <effect> [node.param=v ...]          -> OK <id> <effect> peak= rms=
 *   postprocess <id>                                -> OK <id>
 *   analyze <id>                                    -> OK <id> peak= rms= dc=
 *   convert <id> <kbps>                             -> OK <id> bitrate=
 *   pull <id>                                       -> OKBIN <rate> <ch> <frames>\n<le-f32 bytes>
 *   pipebegin <rate> <channels>                     -> OK <id>
 *   pipechunk <id> <frames>\n<le-f32 bytes>         -> OK <frames>
 *   pipeend <id>                                    -> OK <id>
 *   loadscript <name> <bytes>\n<js source>          -> OK <name>
 *   effects | scripts | history                     -> OK <payload>
 *
 * This file is part of FFmpeg (XER build).
 */

#ifndef AVXERSOCKET_XERSOCKET_H
#define AVXERSOCKET_XERSOCKET_H

#include <stddef.h>
#include <stdint.h>

typedef struct XerSocket XerSocket;

/**
 * Library version / build info (mirrors the other FFmpeg libraries).
 */
unsigned avxersocket_version(void);
const char *avxersocket_configuration(void);
const char *avxersocket_license(void);

/**
 * Connect to a ServerAudio instance. Returns NULL on error (errbuf set).
 */
XerSocket *av_xersocket_connect(const char *host, int port,
                                char *errbuf, int errbuf_size);

/**
 * Disconnect and free. Safe to call with a NULL socket pointer.
 */
void av_xersocket_close(XerSocket **ctx);

/**
 * Send one f32 interleaved buffer; receives the server-side clip id into
 * clip_id. Returns 0 on success, <0 on error.
 */
int av_xersocket_push_f32(XerSocket *ctx, const float *interleaved,
                          int64_t frames, int channels, int sample_rate,
                          char *clip_id, int clip_id_size,
                          char *errbuf, int errbuf_size);

/**
 * Apply a named effect (or "a,b,..." chain handled caller-side one by one)
 * to a clip. `params` is an optional space-separated "node.param=value"
 * list, may be NULL. Returns 0 on success.
 */
int av_xersocket_apply_fx(XerSocket *ctx, const char *clip_id,
                          const char *effect, const char *params,
                          char *errbuf, int errbuf_size);

/**
 * Convert a clip through a lossy bitrate roundtrip (encode+decode at
 * bitrate_kbps). Returns 0 on success.
 */
int av_xersocket_convert_bitrate(XerSocket *ctx, const char *clip_id,
                                 int bitrate_kbps,
                                 char *errbuf, int errbuf_size);

/**
 * Send an arbitrary line command and read the one-line reply.
 * On success the reply text is copied to `reply` (never NULL-truncated
 * beyond reply_size-1). Returns 0 when the reply starts with "OK".
 */
int av_xersocket_query(XerSocket *ctx, const char *cmd,
                       char *reply, int reply_size,
                       char *errbuf, int errbuf_size);

/**
 * Upload a JS effect script to the server (registers its declared chain).
 */
int av_xersocket_load_script(XerSocket *ctx, const char *name,
                             const void *source, int64_t source_size,
                             char *errbuf, int errbuf_size);

/**
 * Pipe (streaming) mode: open a clip, then append f32 chunks.
 * pipe_begin receives the new clip id; pipe_chunk sends raw interleaved
 * frames; pipe_end seals the clip so ops/pull can follow.
 */
int av_xersocket_pipe_begin(XerSocket *ctx, int sample_rate, int channels,
                            char *clip_id, int clip_id_size,
                            char *errbuf, int errbuf_size);
int av_xersocket_pipe_chunk(XerSocket *ctx, const char *clip_id,
                            const float *interleaved, int64_t frames,
                            int channels,
                            char *errbuf, int errbuf_size);
int av_xersocket_pipe_end(XerSocket *ctx, const char *clip_id,
                          char *errbuf, int errbuf_size);

/**
 * Request the server-side postprocess pass (peak normalization).
 */
int av_xersocket_postprocess(XerSocket *ctx, const char *clip_id,
                             char *errbuf, int errbuf_size);

/**
 * Request the analyzer report for a clip.
 */
int av_xersocket_analyze(XerSocket *ctx, const char *clip_id,
                         double *peak, double *rms,
                         char *errbuf, int errbuf_size);

/**
 * Fetch the processed f32 interleaved buffer back.
 * *interleaved is av_malloc'ed, caller frees with av_free-style free
 * (plain free is fine — the buffer is allocated with malloc).
 */
int av_xersocket_pull_f32(XerSocket *ctx, const char *clip_id,
                          float **interleaved, int64_t *frames,
                          int *channels, int *sample_rate,
                          char *errbuf, int errbuf_size);

#endif /* AVXERSOCKET_XERSOCKET_H */
