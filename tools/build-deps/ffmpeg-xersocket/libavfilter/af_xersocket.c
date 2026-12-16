/*
 * xersocket audio filter — bridges decoded audio to a ServerAudio
 * (tools/ServerAudio) TCP endpoint through libavxersocket, runs the
 * requested effect chain server-side and returns the processed buffer.
 *
 * Options: xersocket=host=127.0.0.1:port=7450:fx=gain,eq:postprocess=1:analyze=1
 *
 * This file is part of FFmpeg (XER build).
 */

#include "libavutil/audio_fifo.h"
#include "libavutil/avstring.h"
#include "libavutil/channel_layout.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/samplefmt.h"

#include "audio.h"
#include "avfilter.h"
#include "filters.h"
#include "formats.h"

#include "libavxersocket/xersocket.h"

typedef struct XerSocketContext {
    const AVClass *class;

    const char *host;
    int port;
    const char *fx;
    int postprocess;
    int analyze;
    int pipe;
    int convert;

    AVAudioFifo *fifo;
    int64_t first_pts;

    XerSocket *live;      /* pipe mode: connection kept across activates */
    char pipe_id[128];
    int pipe_started;

    int done;     /* input EOF seen, server pass finished */
    int emitted;  /* output frame already queued downstream */
} XerSocketContext;

#define OFFSET(x) offsetof(XerSocketContext, x)
#define FLAGS (AV_OPT_FLAG_AUDIO_PARAM | AV_OPT_FLAG_FILTERING_PARAM)

static const AVOption xersocket_options[] = {
    { "host",        "ServerAudio host",            OFFSET(host),        AV_OPT_TYPE_STRING, { .str = "127.0.0.1" }, 0, 0, FLAGS },
    { "port",        "ServerAudio port",            OFFSET(port),        AV_OPT_TYPE_INT,    { .i64 = 7450 },        0, 65535, FLAGS },
    { "fx",          "effect names, comma-separated", OFFSET(fx),        AV_OPT_TYPE_STRING, { .str = NULL },        0, 0, FLAGS },
    { "postprocess", "run server postprocess pass", OFFSET(postprocess), AV_OPT_TYPE_BOOL,   { .i64 = 0 },           0, 1, FLAGS },
    { "analyze",     "request analyzer report",     OFFSET(analyze),     AV_OPT_TYPE_BOOL,   { .i64 = 0 },           0, 1, FLAGS },
    { "pipe",        "stream frames via pipebegin/chunk/end", OFFSET(pipe), AV_OPT_TYPE_BOOL,{ .i64 = 0 },           0, 1, FLAGS },
    { "convert",     "server bitrate roundtrip in kbps", OFFSET(convert),  AV_OPT_TYPE_INT,    { .i64 = 0 },           0, 500, FLAGS },
    { NULL },
};

AVFILTER_DEFINE_CLASS(xersocket);

static av_cold int init(AVFilterContext *ctx)
{
    XerSocketContext *s = ctx->priv;
    s->first_pts = AV_NOPTS_VALUE;
    return 0;
}

static av_cold void uninit(AVFilterContext *ctx)
{
    XerSocketContext *s = ctx->priv;
    av_audio_fifo_free(s->fifo);
    av_xersocket_close(&s->live);
}

static int query_formats(const AVFilterContext *ctx,
                         AVFilterFormatsConfig **cfg_in,
                         AVFilterFormatsConfig **cfg_out)
{
    static const int sample_fmts[] = { AV_SAMPLE_FMT_FLTP, AV_SAMPLE_FMT_NONE };
    int ret;
    if ((ret = ff_set_common_formats_from_list2(ctx, cfg_in, cfg_out,
                                              sample_fmts)) < 0)
        return ret;
    if ((ret = ff_set_common_all_samplerates2(ctx, cfg_in, cfg_out)) < 0)
        return ret;
    return ff_set_common_all_channel_counts2(ctx, cfg_in, cfg_out);
}

/* Runs fx/postprocess/convert/analyze on `sock` for clip `id`, then pulls
 * the processed buffer. Returns an FLTP AVFrame or NULL (*reterr set). */
static AVFrame *run_ops_and_pull(AVFilterContext *ctx, XerSocket *sock,
                                 const char *id, int *reterr)
{
    XerSocketContext *s = ctx->priv;
    AVFrame *out = NULL;
    char errbuf[256] = { 0 };
    char *fx_list;
    float *pulled = NULL;
    int ret = AVERROR_EXTERNAL;

    if (s->fx && *s->fx) {
        /* items: "name" or "name|p1=v1;p2=v2" ('|' splits name/params,
         * ';' splits params — comma and colon are filter separators) */
        fx_list = av_strdup(s->fx);
        for (char *save = NULL, *item = av_strtok(fx_list, ",", &save);
             item; item = av_strtok(NULL, ",", &save)) {
            char *bar = strchr(item, '|');
            const char *params = NULL;
            char pbuf[512];
            if (bar) {
                *bar = 0;
                av_strlcpy(pbuf, bar + 1, sizeof(pbuf));
                for (char *p = pbuf; *p; p++)
                    if (*p == ';')
                        *p = ' ';
                params = pbuf;
            }
            av_log(ctx, AV_LOG_INFO, "xersocket: apply %s%s%s\n", item,
                   params ? " " : "", params ? params : "");
            if (av_xersocket_apply_fx(sock, id, item, params,
                                      errbuf, sizeof(errbuf)) < 0) {
                av_free(fx_list);
                goto fail;
            }
        }
        av_freep(&fx_list);
    }
    if (s->postprocess &&
        av_xersocket_postprocess(sock, id, errbuf, sizeof(errbuf)) < 0)
        goto fail;
    if (s->convert > 0 &&
        av_xersocket_convert_bitrate(sock, id, s->convert,
                                     errbuf, sizeof(errbuf)) < 0)
        goto fail;
    if (s->analyze) {
        double peak = 0.0, rms = 0.0;
        if (av_xersocket_analyze(sock, id, &peak, &rms,
                                 errbuf, sizeof(errbuf)) < 0)
            goto fail;
        av_log(ctx, AV_LOG_INFO,
               "xersocket: analyze peak=%.6f rms=%.6f\n", peak, rms);
    }

    {
        int64_t out_frames = 0;
        int out_ch = 0, out_rate = 0;
        if (av_xersocket_pull_f32(sock, id, &pulled, &out_frames,
                                  &out_ch, &out_rate, errbuf, sizeof(errbuf)) < 0)
            goto fail;

        out = ff_get_audio_buffer(ctx->outputs[0], (int)out_frames);
        if (!out) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }
        if (out_ch != out->ch_layout.nb_channels)
            av_log(ctx, AV_LOG_WARNING,
                   "xersocket: server returned %d channels, link negotiated %d"
                   " — copying min()\n", out_ch, out->ch_layout.nb_channels);
        {
            const int copy_ch = out_ch < out->ch_layout.nb_channels
                                ? out_ch : out->ch_layout.nb_channels;
            for (int64_t i = 0; i < out_frames; i++)
                for (int c = 0; c < copy_ch; c++)
                    ((float **)out->data)[c][i] = pulled[i * out_ch + c];
        }
        out->sample_rate = out_rate;
        out->pts = s->first_pts;
    }

    ret = 0;

fail:
    if (ret < 0)
        av_log(ctx, AV_LOG_ERROR, "xersocket: %s\n",
               errbuf[0] ? errbuf : "server transaction failed");
    free(pulled);
    if (ret == 0)
        return out;
    av_frame_free(&out);
    *reterr = ret;
    return NULL;
}

/* Whole-buffer round trip through the server. Returns an AVFrame with the
 * processed samples (FLTP), or NULL on error. */
static AVFrame *server_roundtrip(AVFilterContext *ctx, int *reterr)
{
    XerSocketContext *s = ctx->priv;
    AVFilterLink *inlink = ctx->inputs[0];
    AVFrame *out = NULL;
    char errbuf[256] = { 0 }, id[128] = { 0 };
    XerSocket *sock = NULL;
    float *pushed = NULL;
    int64_t frames;
    int ret = AVERROR_EXTERNAL;

    frames = av_audio_fifo_size(s->fifo);
    if (frames <= 0 || inlink->ch_layout.nb_channels <= 0) {
        *reterr = AVERROR_EOF;
        return NULL;
    }

    sock = av_xersocket_connect(s->host, s->port, errbuf, sizeof(errbuf));
    if (!sock)
        goto fail;

    /* interleave the fifo planes into one f32 buffer */
    pushed = av_malloc_array((size_t)frames * inlink->ch_layout.nb_channels,
                             sizeof(*pushed));
    if (!pushed) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }
    /* drain the fifo into a planar frame, then interleave for the wire */
    {
        AVFrame *tmp = av_frame_alloc();
        const int ch = inlink->ch_layout.nb_channels;
        if (!tmp) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }
        tmp->nb_samples = (int)frames;
        tmp->ch_layout  = inlink->ch_layout;
        tmp->format     = inlink->format;
        tmp->sample_rate = inlink->sample_rate;
        if (av_frame_get_buffer(tmp, 0) < 0 ||
            av_audio_fifo_read(s->fifo, (void **)tmp->data, tmp->nb_samples) < tmp->nb_samples) {
            av_frame_free(&tmp);
            ret = AVERROR(ENOMEM);
            goto fail;
        }
        for (int64_t i = 0; i < frames; i++)
            for (int c = 0; c < ch; c++)
                pushed[i * ch + c] = ((const float **)tmp->data)[c][i];
        av_frame_free(&tmp);
    }

    if (av_xersocket_push_f32(sock, pushed, frames,
                              inlink->ch_layout.nb_channels,
                              inlink->sample_rate,
                              id, sizeof(id), errbuf, sizeof(errbuf)) < 0)
        goto fail;

    out = run_ops_and_pull(ctx, sock, id, &ret);

fail:
    if (ret < 0)
        av_log(ctx, AV_LOG_ERROR, "xersocket: %s\n",
               errbuf[0] ? errbuf : "server transaction failed");
    av_free(pushed);
    av_xersocket_close(&sock);
    if (ret == 0)
        return out;
    av_frame_free(&out);
    *reterr = ret;
    return NULL;
}

/* Pipe mode: lazily open the streaming session on first frame. */
static int pipe_ensure(AVFilterContext *ctx, int sample_rate, int channels)
{
    XerSocketContext *s = ctx->priv;
    char errbuf[256] = { 0 };
    if (s->pipe_started)
        return 0;
    if (!s->live)
        s->live = av_xersocket_connect(s->host, s->port, errbuf, sizeof(errbuf));
    if (!s->live)
        goto fail;
    if (av_xersocket_pipe_begin(s->live, sample_rate, channels,
                                s->pipe_id, sizeof(s->pipe_id),
                                errbuf, sizeof(errbuf)) < 0)
        goto fail;
    s->pipe_started = 1;
    return 0;
fail:
    av_log(ctx, AV_LOG_ERROR, "xersocket: %s\n", errbuf);
    av_xersocket_close(&s->live);
    return AVERROR_EXTERNAL;
}

/* Pipe mode EOF: seal the clip, run ops, pull the result back. */
static AVFrame *pipe_roundtrip(AVFilterContext *ctx, int *reterr)
{
    XerSocketContext *s = ctx->priv;
    AVFrame *out;
    char errbuf[256] = { 0 };

    if (!s->live || !s->pipe_started) {
        *reterr = AVERROR_EOF;
        return NULL;
    }
    if (av_xersocket_pipe_end(s->live, s->pipe_id, errbuf, sizeof(errbuf)) < 0) {
        av_log(ctx, AV_LOG_ERROR, "xersocket: %s\n", errbuf);
        av_xersocket_close(&s->live);
        *reterr = AVERROR_EXTERNAL;
        return NULL;
    }
    out = run_ops_and_pull(ctx, s->live, s->pipe_id, reterr);
    av_xersocket_close(&s->live);
    return out;
}

static int activate(AVFilterContext *ctx)
{
    XerSocketContext *s = ctx->priv;
    AVFilterLink *inlink = ctx->inputs[0];
    AVFilterLink *outlink = ctx->outputs[0];
    AVFrame *in = NULL;
    int ret, status;
    int64_t pts;

    FF_FILTER_FORWARD_STATUS_BACK(outlink, inlink);

    while (!s->done &&
           ff_inlink_queued_samples(inlink) > 0 &&
           (ret = ff_inlink_consume_frame(inlink, &in)) > 0) {
        if (s->first_pts == AV_NOPTS_VALUE)
            s->first_pts = in->pts;
        if (s->pipe) {
            /* streaming mode: forward each frame as a pipe chunk */
            ret = pipe_ensure(ctx, in->sample_rate,
                              in->ch_layout.nb_channels);
            if (ret == 0) {
                const int ch = in->ch_layout.nb_channels;
                float *chunk = av_malloc_array(
                    (size_t)in->nb_samples * ch, sizeof(*chunk));
                if (!chunk)
                    ret = AVERROR(ENOMEM);
                else {
                    for (int i = 0; i < in->nb_samples; i++)
                        for (int c = 0; c < ch; c++)
                            chunk[i * ch + c] =
                                ((const float **)in->data)[c][i];
                    if (av_xersocket_pipe_chunk(s->live, s->pipe_id, chunk,
                                                in->nb_samples, ch,
                                                NULL, 0) < 0)
                        ret = AVERROR_EXTERNAL;
                    av_free(chunk);
                }
            }
        } else {
            if (!s->fifo) {
                s->fifo = av_audio_fifo_alloc(in->format,
                                              in->ch_layout.nb_channels,
                                              4096);
                if (!s->fifo) {
                    av_frame_free(&in);
                    return AVERROR(ENOMEM);
                }
            }
            ret = av_audio_fifo_write(s->fifo, (void **)in->data,
                                      in->nb_samples);
        }
        av_frame_free(&in);
        if (ret < 0)
            return ret;
    }

    if (!s->done &&
        ff_inlink_acknowledge_status(inlink, &status, &pts) &&
        status == AVERROR_EOF) {
        AVFrame *out = s->pipe ? pipe_roundtrip(ctx, &ret)
                             : server_roundtrip(ctx, &ret);
        if (!out)
            return ret;
        s->done = 1;
        ret = ff_filter_frame(outlink, out);
        if (ret < 0)
            return ret;
        ff_outlink_set_status(outlink, AVERROR_EOF, pts);
        return 0;
    }

    if (!s->done) {
        ff_inlink_request_frame(inlink);
        return 0;
    }
    return 0;
}

static const AVFilterPad af_xersocket_inputs[] = {
    {
        .name = "default",
        .type = AVMEDIA_TYPE_AUDIO,
    },
};

static const AVFilterPad af_xersocket_outputs[] = {
    {
        .name = "default",
        .type = AVMEDIA_TYPE_AUDIO,
    },
};

const AVFilter ff_af_xersocket = {
    .name        = "xersocket",
    .description = NULL_IF_CONFIG_SMALL(
        "Bridge audio to a XER ServerAudio endpoint (TCP fx/postprocess/analyze)."),
    .priv_size   = sizeof(XerSocketContext),
    .priv_class  = &xersocket_class,
    .init        = init,
    .uninit      = uninit,
    .activate    = activate,
    FILTER_INPUTS(af_xersocket_inputs),
    FILTER_OUTPUTS(af_xersocket_outputs),
    FILTER_QUERY_FUNC2(query_formats),
    .flags       = AVFILTER_FLAG_SUPPORT_TIMELINE_INTERNAL,
};
