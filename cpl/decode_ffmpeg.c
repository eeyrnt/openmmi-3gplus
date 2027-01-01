/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/decode_ffmpeg -- libavcodec implementation of the cp_video_sink and
 * cp_audio_sink seams. See decode_ffmpeg.h. Link against libavcodec + libavutil
 * (pkg-config --cflags --libs libavcodec libavutil).
 */
#include "decode_ffmpeg.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <libavcodec/avcodec.h>
#include <libavutil/mem.h>
#include <libavutil/samplefmt.h>
#include <libavutil/channel_layout.h>

/* ---------------------------------------------------------------- video --- */

struct cp_ffmpeg_video {
    cp_yuv_cb       cb;
    void           *cb_user;
    AVCodecContext *ctx;
    AVPacket       *pkt;
    AVFrame        *frame;
    uint8_t        *buf;    /* reusable padded copy of the current AU */
    int             buf_cap;
};

static int ensure_buf(uint8_t **buf, int *cap, int need)
{
    if (*cap >= need) return 0;
    uint8_t *n = realloc(*buf, (size_t)need);
    if (!n) return AV_ENOMEM;
    *buf = n; *cap = need;
    return 0;
}

static int vid_configure(void *user, int codec, int width, int height,
                         const uint8_t *config, int config_len)
{
    struct cp_ffmpeg_video *v = user;
    if (codec != AV_CODEC_H264) return AV_EPARSE;

    const AVCodec *dec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!dec) return AV_EPARSE;

    if (v->ctx) { avcodec_free_context(&v->ctx); }
    v->ctx = avcodec_alloc_context3(dec);
    if (!v->ctx) return AV_ENOMEM;

    if (width > 0)  v->ctx->width  = width;
    if (height > 0) v->ctx->height = height;

    /* Annex-B SPS+PPS as extradata: libavcodec's H.264 decoder takes raw
     * Annex-B extradata directly (no avcC wrapping). Harmless that feed()
     * also prepends SPS/PPS on IDRs -- in-band duplicates are ignored. */
    if (config && config_len > 0) {
        v->ctx->extradata = av_mallocz((size_t)config_len + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!v->ctx->extradata) { avcodec_free_context(&v->ctx); return AV_ENOMEM; }
        memcpy(v->ctx->extradata, config, (size_t)config_len);
        v->ctx->extradata_size = config_len;
    }
    if (avcodec_open2(v->ctx, dec, NULL) < 0) {
        avcodec_free_context(&v->ctx);
        return AV_EPARSE;
    }
    return AV_OK;
}

static int vid_feed(void *user, const uint8_t *au, int au_len, int is_idr)
{
    (void)is_idr;
    struct cp_ffmpeg_video *v = user;
    if (!v->ctx) return AV_EPARSE;   /* configure() first */
    if (au_len <= 0) return AV_OK;

    if (ensure_buf(&v->buf, &v->buf_cap, au_len + AV_INPUT_BUFFER_PADDING_SIZE) < 0)
        return AV_ENOMEM;
    memcpy(v->buf, au, (size_t)au_len);
    memset(v->buf + au_len, 0, AV_INPUT_BUFFER_PADDING_SIZE);

    v->pkt->data = v->buf;
    v->pkt->size = au_len;
    if (avcodec_send_packet(v->ctx, v->pkt) < 0)
        return -1;               /* decode error -> caller requests a keyframe */

    int rc = 0;
    for (;;) {
        int r = avcodec_receive_frame(v->ctx, v->frame);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
        if (r < 0) { rc = -1; break; }
        if (v->frame->format != AV_PIX_FMT_YUV420P) {
            /* CarPlay is 8-bit 4:2:0; anything else would need libswscale.
             * ponytail: add sws only if a non-420p stream ever shows up. */
            av_frame_unref(v->frame);
            rc = -1; continue;
        }
        const uint8_t *const planes[3] = { v->frame->data[0], v->frame->data[1], v->frame->data[2] };
        const int strides[3] = { v->frame->linesize[0], v->frame->linesize[1], v->frame->linesize[2] };
        int64_t pts = (v->frame->pts == AV_NOPTS_VALUE) ? -1 : v->frame->pts;
        v->cb(v->cb_user, v->frame->width, v->frame->height, planes, strides, pts);
        av_frame_unref(v->frame);
    }
    return rc;
}

static void vid_reset(void *user)
{
    struct cp_ffmpeg_video *v = user;
    if (v->ctx) avcodec_flush_buffers(v->ctx);
}

struct cp_ffmpeg_video *cp_ffmpeg_video_new(cp_yuv_cb cb, void *cb_user)
{
    if (!cb) return NULL;
    struct cp_ffmpeg_video *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->cb = cb; v->cb_user = cb_user;
    v->pkt = av_packet_alloc();
    v->frame = av_frame_alloc();
    if (!v->pkt || !v->frame) { cp_ffmpeg_video_free(v); return NULL; }
    return v;
}

struct cp_video_sink cp_ffmpeg_video_sink(struct cp_ffmpeg_video *v)
{
    struct cp_video_sink s;
    s.user = v;
    s.configure = vid_configure;
    s.feed = vid_feed;
    s.reset = vid_reset;
    return s;
}

void cp_ffmpeg_video_free(struct cp_ffmpeg_video *v)
{
    if (!v) return;
    if (v->ctx)   avcodec_free_context(&v->ctx);
    if (v->pkt)   av_packet_free(&v->pkt);
    if (v->frame) av_frame_free(&v->frame);
    free(v->buf);
    free(v);
}

/* ---------------------------------------------------------------- audio --- */

struct cp_ffmpeg_audio {
    cp_pcm_cb       cb;
    void           *cb_user;
    AVCodecContext *ctx;      /* NULL for PCM passthrough */
    AVPacket       *pkt;
    AVFrame        *frame;
    uint8_t        *buf;
    int             buf_cap;
    int             pcm_rate, pcm_ch;   /* for the PCM passthrough path */
    int16_t        *ilv;      /* interleave scratch for planar formats */
    int             ilv_cap;  /* in samples */
};

/* AAC-LC AudioSpecificConfig (2 bytes) from rate/channels. CarPlay sends raw AAC
 * (no ADTS), so the decoder needs the ASC as extradata.
 * ponytail: AAC-ELD and the exact config really come from the RTSP SETUP magic
 * cookie; this synth covers LC, which is streams 101/102. Pass the cookie
 * through configure() (seam change) when wiring ELD stream 100 for real. */
static int aac_lc_asc(int rate, int ch, uint8_t out[2])
{
    static const int tbl[] = {96000,88200,64000,48000,44100,32000,24000,
                              22050,16000,12000,11025,8000,7350};
    int idx = -1, i;
    for (i = 0; i < (int)(sizeof tbl / sizeof tbl[0]); i++)
        if (tbl[i] == rate) { idx = i; break; }
    if (idx < 0 || ch < 1 || ch > 7) return -1;
    out[0] = (uint8_t)((2 << 3) | (idx >> 1));       /* objType=2(LC) | freqIdx hi */
    out[1] = (uint8_t)(((idx & 1) << 7) | (ch << 3)); /* freqIdx lo | chanCfg | 0s */
    return 2;
}

static int aud_configure(void *user, int stream_type, int codec,
                         int sample_rate, int channels)
{
    (void)stream_type;
    struct cp_ffmpeg_audio *a = user;

    if (codec == AU_CODEC_PCM) {           /* LPCM S16: nothing to decode */
        a->pcm_rate = sample_rate; a->pcm_ch = channels;
        return AU_OK;
    }

    enum AVCodecID id = (codec == AU_CODEC_OPUS) ? AV_CODEC_ID_OPUS : AV_CODEC_ID_AAC;
    const AVCodec *dec = avcodec_find_decoder(id);
    if (!dec) return AU_EPARSE;

    if (a->ctx) avcodec_free_context(&a->ctx);
    a->ctx = avcodec_alloc_context3(dec);
    if (!a->ctx) return AU_ENOMEM;
    a->ctx->sample_rate = sample_rate;
    av_channel_layout_default(&a->ctx->ch_layout, channels);

    if (id == AV_CODEC_ID_AAC) {
        uint8_t asc[2];
        if (aac_lc_asc(sample_rate, channels, asc) == 2) {
            a->ctx->extradata = av_mallocz(2 + AV_INPUT_BUFFER_PADDING_SIZE);
            if (!a->ctx->extradata) { avcodec_free_context(&a->ctx); return AU_ENOMEM; }
            memcpy(a->ctx->extradata, asc, 2);
            a->ctx->extradata_size = 2;
        }
    }
    if (avcodec_open2(a->ctx, dec, NULL) < 0) {
        avcodec_free_context(&a->ctx);
        return AU_EPARSE;
    }
    return AU_OK;
}

/* clamp a float sample [-1,1] to int16 */
static int16_t f2s16(float f)
{
    int v = (int)lrintf(f * 32767.0f);
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

/* Convert one decoded AVFrame to interleaved S16 and emit. */
static int emit_frame(struct cp_ffmpeg_audio *a, AVFrame *f, uint32_t rtp_ts)
{
    int ch = f->ch_layout.nb_channels, n = f->nb_samples, i, c;
    if (ch < 1 || n < 1) return 0;
    if (a->ilv_cap < n * ch) {
        int16_t *p = realloc(a->ilv, (size_t)n * ch * sizeof(int16_t));
        if (!p) return AU_ENOMEM;
        a->ilv = p; a->ilv_cap = n * ch;
    }
    switch (f->format) {
    case AV_SAMPLE_FMT_FLTP:
        for (i = 0; i < n; i++)
            for (c = 0; c < ch; c++)
                a->ilv[i*ch + c] = f2s16(((const float *)f->extended_data[c])[i]);
        break;
    case AV_SAMPLE_FMT_S16P:
        for (i = 0; i < n; i++)
            for (c = 0; c < ch; c++)
                a->ilv[i*ch + c] = ((const int16_t *)f->extended_data[c])[i];
        break;
    case AV_SAMPLE_FMT_S16:        /* already interleaved */
        memcpy(a->ilv, f->data[0], (size_t)n * ch * sizeof(int16_t));
        break;
    case AV_SAMPLE_FMT_FLT:
        for (i = 0; i < n * ch; i++)
            a->ilv[i] = f2s16(((const float *)f->data[0])[i]);
        break;
    default:
        return -1;   /* unexpected format; add swresample if it ever happens */
    }
    a->cb(a->cb_user, f->sample_rate, ch, a->ilv, n, rtp_ts);
    return 0;
}

static int aud_feed(void *user, const uint8_t *frame, int len, uint32_t rtp_ts)
{
    struct cp_ffmpeg_audio *a = user;
    if (len <= 0) return AU_OK;

    if (!a->ctx) {                 /* PCM passthrough: frame is S16LE interleaved */
        int n = len / 2 / (a->pcm_ch > 0 ? a->pcm_ch : 1);
        a->cb(a->cb_user, a->pcm_rate, a->pcm_ch, (const int16_t *)frame, n, rtp_ts);
        return AU_OK;
    }

    if (ensure_buf(&a->buf, &a->buf_cap, len + AV_INPUT_BUFFER_PADDING_SIZE) < 0)
        return AU_ENOMEM;
    memcpy(a->buf, frame, (size_t)len);
    memset(a->buf + len, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    a->pkt->data = a->buf;
    a->pkt->size = len;
    if (avcodec_send_packet(a->ctx, a->pkt) < 0) return -1;

    int rc = 0;
    for (;;) {
        int r = avcodec_receive_frame(a->ctx, a->frame);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
        if (r < 0) { rc = -1; break; }
        if (emit_frame(a, a->frame, rtp_ts) < 0) rc = -1;
        av_frame_unref(a->frame);
    }
    return rc;
}

static void aud_reset(void *user)
{
    struct cp_ffmpeg_audio *a = user;
    if (a->ctx) avcodec_flush_buffers(a->ctx);
}

struct cp_ffmpeg_audio *cp_ffmpeg_audio_new(cp_pcm_cb cb, void *cb_user)
{
    if (!cb) return NULL;
    struct cp_ffmpeg_audio *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->cb = cb; a->cb_user = cb_user;
    a->pkt = av_packet_alloc();
    a->frame = av_frame_alloc();
    if (!a->pkt || !a->frame) { cp_ffmpeg_audio_free(a); return NULL; }
    return a;
}

struct cp_audio_sink cp_ffmpeg_audio_sink(struct cp_ffmpeg_audio *a)
{
    struct cp_audio_sink s;
    s.user = a;
    s.configure = aud_configure;
    s.feed = aud_feed;
    s.reset = aud_reset;
    return s;
}

void cp_ffmpeg_audio_free(struct cp_ffmpeg_audio *a)
{
    if (!a) return;
    if (a->ctx)   avcodec_free_context(&a->ctx);
    if (a->pkt)   av_packet_free(&a->pkt);
    if (a->frame) av_frame_free(&a->frame);
    free(a->buf);
    free(a->ilv);
    free(a);
}
