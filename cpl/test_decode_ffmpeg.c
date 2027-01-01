/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test for cpl/decode_ffmpeg: proves the libavcodec sinks actually
 * decode what CarPlay sends. Generates (via the ffmpeg CLI) a real H.264 *High*
 * Profile + CABAC Annex-B clip and a raw AAC-LC stream, drives them through the
 * cp_video_sink / cp_audio_sink seams, and checks decoded I420 frames and PCM
 * samples come out the downstream callbacks. No network, no DSP.
 *
 * Needs the ffmpeg CLI on PATH (same FFmpeg the harness reference uses). If it
 * is missing the test SKIPs (exit 0) rather than failing.
 *
 * Build/run:
 *   cc -O2 -std=gnu99 -Wall -Wextra $(pkg-config --cflags libavcodec libavutil) \
 *      cpl/test_decode_ffmpeg.c cpl/decode_ffmpeg.c \
 *      $(pkg-config --libs libavcodec libavutil) -lm -o /tmp/t && /tmp/t
 */
#include "decode_ffmpeg.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libavutil/log.h>

/* ---- downstream sinks: just tally what the decoder hands us ---- */
struct vtally { int frames, w, h; };
static void on_yuv(void *user, int w, int h, const uint8_t *const planes[3],
                   const int strides[3], int64_t pts)
{
    (void)pts;
    struct vtally *t = user;
    assert(planes[0] && planes[1] && planes[2]);
    assert(strides[0] >= w && strides[1] >= w/2 && strides[2] >= w/2);
    t->frames++; t->w = w; t->h = h;
}

struct atally { long samples; int rate, ch; };
static void on_pcm(void *user, int rate, int ch, const int16_t *s, int n, uint32_t ts)
{
    (void)ts;
    struct atally *t = user;
    assert(s && n > 0);
    t->samples += n; t->rate = rate; t->ch = ch;
}

/* ---- helpers ---- */
static int have_ffmpeg(void) { return system("ffmpeg -version >/dev/null 2>&1") == 0; }

static unsigned char *slurp(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f); *len = n; return b;
}

/* next Annex-B start code (00 00 01) at or after i; returns offset or n */
static long next_sc(const unsigned char *b, long n, long i)
{
    for (; i + 2 < n; i++)
        if (b[i] == 0 && b[i+1] == 0 && b[i+2] == 1) return i;
    return n;
}

static int test_video(const char *dir)
{
    char clip[512], cmd[1024];
    snprintf(clip, sizeof clip, "%s/v.h264", dir);
    /* 320x240, 25fps, 1s, High + CABAC + 8x8 transform (the real CarPlay shape) */
    snprintf(cmd, sizeof cmd,
        "ffmpeg -hide_banner -nostdin -y -f lavfi -i testsrc2=size=320x240:rate=25:d=1 "
        "-c:v libx264 -profile:v high -level 3.1 -x264-params cabac=1:8x8dct=1 "
        "-pix_fmt yuv420p -g 15 -f h264 %s >/dev/null 2>&1", clip);
    if (system(cmd) != 0) { fprintf(stderr, "  video: ffmpeg encode failed\n"); return 1; }

    long n; unsigned char *b = slurp(clip, &n);
    assert(b && n > 0);

    struct vtally vt = {0,0,0};
    struct cp_ffmpeg_video *v = cp_ffmpeg_video_new(on_yuv, &vt);
    assert(v);
    struct cp_video_sink sink = cp_ffmpeg_video_sink(v);

    /* walk NALs: capture SPS(7)+PPS(8) for configure(), verify High, feed each */
    unsigned char cfg[256]; int cfg_len = 0, configured = 0, saw_high = 0, sps = 0, pps = 0;
    long i = next_sc(b, n, 0);
    while (i < n) {
        long start = i;
        long end = next_sc(b, n, i + 3);
        const unsigned char *nal = b + start;           /* includes 00 00 01 */
        int hdr = b[start + 3] & 0x1f;                  /* nal_unit_type */
        if (hdr == 7) { saw_high = (b[start + 4] == 100); /* profile_idc */
                        if (cfg_len + (end-start) <= (long)sizeof cfg) {
                            memcpy(cfg + cfg_len, nal, (size_t)(end-start)); cfg_len += (int)(end-start); sps = 1; } }
        else if (hdr == 8) { if (cfg_len + (end-start) <= (long)sizeof cfg) {
                            memcpy(cfg + cfg_len, nal, (size_t)(end-start)); cfg_len += (int)(end-start); pps = 1; } }
        if (sps && pps && !configured) {
            assert(sink.configure(sink.user, AV_CODEC_H264, 320, 240, cfg, cfg_len) == AV_OK);
            configured = 1;
        }
        if (configured) {
            int is_idr = (hdr == 5);
            sink.feed(sink.user, nal, (int)(end - start), is_idr);
        }
        i = end;
    }
    sink.feed(sink.user, NULL, 0, 0);   /* no-op flush path */

    printf("  video: profile_idc=%d (High=%d), decoded %d frames @ %dx%d\n",
           saw_high ? 100 : -1, saw_high, vt.frames, vt.w, vt.h);
    assert(saw_high);                 /* it really is High Profile */
    assert(vt.frames >= 10);          /* ~25 frames in; allow decoder latency */
    assert(vt.w == 320 && vt.h == 240);

    cp_ffmpeg_video_free(v);
    free(b);
    return 0;
}

static int test_audio(const char *dir)
{
    char clip[512], cmd[1024];
    snprintf(clip, sizeof clip, "%s/a.adts", dir);
    snprintf(cmd, sizeof cmd,
        "ffmpeg -hide_banner -nostdin -y -f lavfi -i sine=frequency=440:duration=1 "
        "-ar 44100 -ac 2 -c:a aac -f adts %s >/dev/null 2>&1", clip);
    if (system(cmd) != 0) { fprintf(stderr, "  audio: ffmpeg encode failed\n"); return 1; }

    long n; unsigned char *b = slurp(clip, &n);
    assert(b && n > 0);

    struct atally at = {0,0,0};
    struct cp_ffmpeg_audio *a = cp_ffmpeg_audio_new(on_pcm, &at);
    assert(a);
    struct cp_audio_sink sink = cp_ffmpeg_audio_sink(a);
    assert(sink.configure(sink.user, AU_STREAM_MAIN_HIGH, AU_CODEC_AAC_LC, 44100, 2) == AU_OK);

    /* split ADTS into raw AAC frames (strip the 7/9-byte header) and feed */
    long i = 0; int fed = 0;
    while (i + 7 <= n) {
        if (!(b[i] == 0xFF && (b[i+1] & 0xF0) == 0xF0)) { i++; continue; }  /* sync */
        int prot_absent = b[i+1] & 1;
        int hlen = prot_absent ? 7 : 9;
        long flen = ((long)(b[i+3] & 3) << 11) | ((long)b[i+4] << 3) | (b[i+5] >> 5);
        if (flen < hlen || i + flen > n) break;
        sink.feed(sink.user, b + i + hlen, (int)(flen - hlen), (uint32_t)(fed * 1024));
        fed++; i += flen;
    }

    printf("  audio: fed %d AAC frames, decoded %ld samples @ %d Hz, %d ch\n",
           fed, at.samples, at.rate, at.ch);
    assert(fed > 0);
    assert(at.rate == 44100 && at.ch == 2);
    assert(at.samples >= 40000);      /* ~44100 in 1s; allow encoder priming */

    cp_ffmpeg_audio_free(a);
    free(b);
    return 0;
}

int main(void)
{
    av_log_set_level(AV_LOG_QUIET);   /* NAL-by-NAL feed makes the decoder chatty */
    if (!have_ffmpeg()) {
        printf("[decode_ffmpeg] SKIP: ffmpeg CLI not on PATH\n");
        return 0;
    }
    char dir[] = "/tmp/cpl_dec_XXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }

    int rc = test_video(dir) | test_audio(dir);

    char rm[600]; snprintf(rm, sizeof rm, "rm -rf '%s'", dir); (void)!system(rm);
    if (rc == 0) printf("[decode_ffmpeg] OK: H.264 High + AAC decode through the seam\n");
    return rc;
}
