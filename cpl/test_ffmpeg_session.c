/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test: the FFmpeg decoder backend (cpl/decode_ffmpeg) wired in as the
 * session's decoder + audio sinks and driven END TO END through cp_session's
 * public feed API -- not the sinks in isolation (test_decode_ffmpeg), not
 * recording stubs (test_airplay_session). This proves the coordinator actually
 * routes real media into the real decoder.
 *
 *   video 110: real H.264 High+CABAC, framed as encrypted stream-110 screen
 *              messages (ChaCha20-Poly1305 via Monocypher, the same screen
 *              cipher the session installs, keyed 0x5A.. by the mock keyfn),
 *              through cp_session_feed_video -> decrypt -> Annex-B -> FFmpeg ->
 *              I420 out the YUV callback.
 *   audio 102: real AAC-LC in RTP, through cp_session_feed_audio -> depacketize
 *              -> FFmpeg -> interleaved S16 PCM out the PCM callback.
 *
 * Clips come from the ffmpeg CLI (same FFmpeg the harness reference uses). If
 * ffmpeg or libavcodec is absent the test SKIPs (exit 0) rather than failing.
 */
#include "airplay_session.h"
#include "decode_ffmpeg.h"
#include "vendor/monocypher/monocypher.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libavutil/log.h>

/* ---- decoded-frame tallies (downstream of the whole pipeline) ---- */
struct vtally { int frames, w, h; };
static void on_yuv(void *u, int w, int h, const uint8_t *const p[3], const int st[3], int64_t pts)
{ (void)pts; struct vtally *t = u; assert(p[0] && p[1] && p[2]); assert(st[0] >= w);
  t->frames++; t->w = w; t->h = h; }

struct atally { long samples; int rate, ch; };
static void on_pcm(void *u, int rate, int ch, const int16_t *s, int n, uint32_t ts)
{ (void)ts; struct atally *t = u; assert(s && n > 0); t->samples += n; t->rate = rate; t->ch = ch; }

/* ---- session mocks (same shape as test_airplay_session) ---- */
static uint64_t now_fn(void *u) { (void)u; return 1; }
static int keyfn(void *u, int st, uint64_t cid, int fp, unsigned char k[32])
{ (void)u; (void)st; (void)cid; (void)fp; memset(k, 0x5A, 32); return 0; }
static int be_g(void *c, uint32_t g) { (void)c; (void)g; return 0; }
static int be_r(void *c, enum cp_app_resource r) { (void)c; (void)r; return 0; }

/* the key the mock keyfn hands the session for the screen stream */
static const unsigned char SKEY[32] = {
    0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A, 0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,
    0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A, 0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A,0x5A };

/* ---- ffmpeg CLI + file helpers (as in test_decode_ffmpeg) ---- */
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

/* strip trailing 0x00 (they are start-code padding, not NAL data) */
static int trim(const unsigned char *p, long n) { while (n && p[n-1] == 0) n--; return (int)n; }

/* screen-cipher nonce: bytes 4..11 = counter little-endian (matches the glue) */
static void screen_nonce(unsigned char iv[12], uint64_t ctr)
{ unsigned i; memset(iv, 0, 12); for (i = 4; i < 12; i++) { iv[i] = (unsigned char)ctr; ctr >>= 8; } }

/* encrypt an AVCC access unit as an opcode-0 screen body: body = ciphertext ||
 * 16-byte Poly1305 tag, keyed SKEY with the per-frame counter nonce. */
static int enc_body(uint64_t ctr, const unsigned char *plain, int plen, unsigned char *body)
{
    unsigned char iv[12];
    crypto_aead_ctx ctx;
    screen_nonce(iv, ctr);
    crypto_aead_init_ietf(&ctx, SKEY, iv);
    crypto_aead_write(&ctx, body, body + plen, (const uint8_t *)0, 0, plain, (size_t)plen);
    crypto_wipe(&ctx, sizeof ctx);
    return plen + 16;
}

/* build + feed one stream-110 message: 128-byte header (body len LE @0, opcode
 * @4) immediately followed by the body. Returns cp_session_feed_video's code. */
static int feed_msg(struct cp_session *s, unsigned op, const unsigned char *body, int blen)
{
    unsigned char *msg = malloc((size_t)(128 + blen));
    int r;
    assert(msg);
    memset(msg, 0, 128);
    msg[0] = blen & 0xff; msg[1] = (blen >> 8) & 0xff;
    msg[2] = (blen >> 16) & 0xff; msg[3] = (blen >> 24) & 0xff;
    msg[4] = op & 0xff;
    if (blen) memcpy(msg + 128, body, (size_t)blen);
    r = cp_session_feed_video(s, msg, (size_t)(128 + blen));
    free(msg);
    return r;
}

/* mock cp_app + backend (the glue fires cp_app_first_frame on the first IDR; we
 * only need it not to crash -- decode is independent of lifecycle state here) */
static void app_init(struct cp_app *app, struct cp_app_backend *be)
{
    be->context = NULL; be->start = be_g; be->stop = be_g; be->promote = be_g;
    be->acquire = be_r; be->release = be_r;
    cp_app_init(app, be, 0);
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

    long n; unsigned char *b = slurp(clip, &n); assert(b && n > 0);

    struct vtally vt = {0,0,0}; struct atally at = {0,0,0};
    struct cp_ffmpeg_video *v = cp_ffmpeg_video_new(on_yuv, &vt); assert(v);
    struct cp_ffmpeg_audio *a = cp_ffmpeg_audio_new(on_pcm, &at); assert(a);  /* sink required by create */
    struct cp_video_sink vsink = cp_ffmpeg_video_sink(v);
    struct cp_audio_sink asink = cp_ffmpeg_audio_sink(a);

    struct cp_app app; struct cp_app_backend be; app_init(&app, &be);
    struct cp_session *s = cp_session_create(&app, keyfn, NULL, now_fn, NULL, &vsink, &asink);
    assert(s);
    assert(cp_session_open_stream(s, 110, 1, 0, 0, 0) == 0);

    /* collect the first SPS(7)+PPS(8) into an avcC config record; note profile */
    unsigned char sps[256], pps[64]; int spsl = 0, ppsl = 0, saw_high = 0;
    long i = next_sc(b, n, 0);
    while (i < n && !(spsl && ppsl)) {
        long end = next_sc(b, n, i + 3);
        const unsigned char *p = b + i + 3; int plen = trim(p, end - (i + 3));
        int type = plen ? (p[0] & 0x1f) : 0;
        if (type == 7 && plen <= (int)sizeof sps) { saw_high = (p[1] == 100); memcpy(sps, p, (size_t)plen); spsl = plen; }
        else if (type == 8 && plen <= (int)sizeof pps) { memcpy(pps, p, (size_t)plen); ppsl = plen; }
        i = end;
    }
    assert(spsl && ppsl);

    unsigned char avcc[512]; int al = 0;
    avcc[al++] = 1;                 /* configurationVersion */
    avcc[al++] = sps[1];            /* AVCProfileIndication  */
    avcc[al++] = sps[2];            /* profile_compatibility */
    avcc[al++] = sps[3];            /* AVCLevelIndication    */
    avcc[al++] = 0xFF;              /* 0xFC | lengthSizeMinusOne=3 */
    avcc[al++] = 0xE1;              /* 0xE0 | numSPS=1 */
    avcc[al++] = (unsigned char)(spsl >> 8); avcc[al++] = (unsigned char)spsl;
    memcpy(avcc + al, sps, (size_t)spsl); al += spsl;
    avcc[al++] = 1;                 /* numPPS = 1 */
    avcc[al++] = (unsigned char)(ppsl >> 8); avcc[al++] = (unsigned char)ppsl;
    memcpy(avcc + al, pps, (size_t)ppsl); al += ppsl;
    assert(feed_msg(s, 1u, avcc, al) == AV_OK);

    /* feed every VCL NAL (types 1..5) as an encrypted opcode-0 screen message */
    uint64_t ctr = 0;
    i = next_sc(b, n, 0);
    while (i < n) {
        long end = next_sc(b, n, i + 3);
        const unsigned char *p = b + i + 3; int plen = trim(p, end - (i + 3));
        int type = plen ? (p[0] & 0x1f) : 0;
        if (type >= 1 && type <= 5) {
            static unsigned char plain[1 << 17], body[(1 << 17) + 16];
            int pl = 0;
            assert(4 + plen <= (int)sizeof plain);
            plain[pl++] = (unsigned char)(plen >> 24); plain[pl++] = (unsigned char)(plen >> 16);
            plain[pl++] = (unsigned char)(plen >> 8);  plain[pl++] = (unsigned char)plen;
            memcpy(plain + pl, p, (size_t)plen); pl += plen;
            assert(feed_msg(s, 0u, body, enc_body(ctr++, plain, pl, body)) == AV_OK);
        }
        i = end;
    }

    printf("  video: High=%d, decoded %d frames @ %dx%d through cp_session\n",
           saw_high, vt.frames, vt.w, vt.h);
    assert(saw_high);                 /* the stream really is High Profile */
    assert(vt.frames >= 10);          /* ~25 fed; allow decoder latency */
    assert(vt.w == 320 && vt.h == 240);

    cp_session_destroy(s);            /* destroy session before freeing backends */
    cp_ffmpeg_video_free(v);
    cp_ffmpeg_audio_free(a);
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

    long n; unsigned char *b = slurp(clip, &n); assert(b && n > 0);

    struct vtally vt = {0,0,0}; struct atally at = {0,0,0};
    struct cp_ffmpeg_video *v = cp_ffmpeg_video_new(on_yuv, &vt); assert(v);  /* sink required by create */
    struct cp_ffmpeg_audio *a = cp_ffmpeg_audio_new(on_pcm, &at); assert(a);
    struct cp_video_sink vsink = cp_ffmpeg_video_sink(v);
    struct cp_audio_sink asink = cp_ffmpeg_audio_sink(a);

    struct cp_app app; struct cp_app_backend be; app_init(&app, &be);
    struct cp_session *s = cp_session_create(&app, keyfn, NULL, now_fn, NULL, &vsink, &asink);
    assert(s);
    assert(cp_session_open_stream(s, 102, 2, AU_CODEC_AAC_LC, 44100, 2) == 0);

    /* split ADTS -> raw AAC frames, wrap each in a 12-byte RTP header, feed */
    long i = 0; int fed = 0; uint16_t seq = 0;
    while (i + 7 <= n) {
        if (!(b[i] == 0xFF && (b[i+1] & 0xF0) == 0xF0)) { i++; continue; }      /* sync */
        int hlen = (b[i+1] & 1) ? 7 : 9;                                       /* CRC absent? */
        long flen = ((long)(b[i+3] & 3) << 11) | ((long)b[i+4] << 3) | (b[i+5] >> 5);
        if (flen < hlen || i + flen > n) break;
        int fl = (int)(flen - hlen);
        unsigned char pkt[2048]; uint32_t ts = (uint32_t)(fed * 1024);
        assert(12 + fl <= (int)sizeof pkt);
        pkt[0] = 0x80; pkt[1] = 96;
        pkt[2] = (unsigned char)(seq >> 8); pkt[3] = (unsigned char)seq;
        pkt[4] = ts >> 24; pkt[5] = ts >> 16; pkt[6] = ts >> 8; pkt[7] = (unsigned char)ts;
        pkt[8] = 0; pkt[9] = 0; pkt[10] = 0; pkt[11] = 1;                       /* SSRC */
        memcpy(pkt + 12, b + i + hlen, (size_t)fl);
        assert(cp_session_feed_audio(s, 102, pkt, (size_t)(12 + fl)) == AU_OK);
        seq++; fed++; i += flen;
    }

    printf("  audio: fed %d AAC frames, decoded %ld samples @ %d Hz, %d ch through cp_session\n",
           fed, at.samples, at.rate, at.ch);
    assert(fed > 0);
    assert(at.rate == 44100 && at.ch == 2);
    assert(at.samples >= 40000);      /* ~44100 in 1s; allow encoder priming */

    cp_session_destroy(s);
    cp_ffmpeg_audio_free(a);
    cp_ffmpeg_video_free(v);
    free(b);
    return 0;
}

int main(void)
{
    av_log_set_level(AV_LOG_QUIET);   /* NAL-by-NAL feed makes the decoder chatty */
    if (!have_ffmpeg()) {
        printf("[ffmpeg_session] SKIP: ffmpeg CLI not on PATH\n");
        return 0;
    }
    char dir[] = "/tmp/cpl_sess_XXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }

    int rc = test_video(dir) | test_audio(dir);

    char rm[600]; snprintf(rm, sizeof rm, "rm -rf '%s'", dir); (void)!system(rm);
    if (rc == 0) printf("[ffmpeg_session] OK: H.264 High + AAC decode through cp_session\n");
    return rc;
}
