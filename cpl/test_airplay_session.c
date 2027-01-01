/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test for cpl/airplay_session: the coordinator wires the right
 * receiver per opened stream, derives keys through the provider, routes bytes
 * to the matching receiver, builds the mic uplink, and tears everything down.
 * Mock key provider, sinks, clock and cp_app backend; the video first-frame ->
 * ACTIVE promotion itself is covered by test_airplay_video_glue, so this proves
 * the composition, not the H.264 path again.
 */
#include "airplay_session.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* ---- mocks ---- */
static uint64_t g_clk = 1;
static uint64_t now_fn(void *u) { (void)u; return g_clk; }

static int keyfn(void *u, int st, uint64_t cid, int fp, unsigned char key[32])
{ (void)u; (void)st; (void)cid; (void)fp; memset(key, 0x5A, 32); return 0; }

static int be_g(void *c, uint32_t g) { (void)c; (void)g; return 0; }
static int be_r(void *c, enum cp_app_resource r) { (void)c; (void)r; return 0; }

struct vmock { int cfg, feed, reset; };
static int v_cfg(void *u, int codec, int w, int h, const uint8_t *c, int cl)
{ struct vmock *m = u; (void)codec; (void)w; (void)h; (void)c; (void)cl; m->cfg++; return 0; }
static int v_feed(void *u, const uint8_t *au, int n, int idr)
{ struct vmock *m = u; (void)au; (void)n; (void)idr; m->feed++; return 0; }
static void v_reset(void *u) { struct vmock *m = u; m->reset++; }

struct amock { int cfg, feed; uint32_t last_ts; unsigned char last_first; };
static int a_cfg(void *u, int st, int codec, int rate, int ch)
{ struct amock *m = u; (void)st; (void)codec; (void)rate; (void)ch; m->cfg++; return 0; }
static int a_feed(void *u, const uint8_t *f, int n, uint32_t ts)
{ struct amock *m = u; m->feed++; m->last_ts = ts; m->last_first = n ? f[0] : 0; return 0; }
static void a_reset(void *u) { (void)u; }

static int make_rtp(unsigned char *o, uint16_t seq, uint32_t ts, unsigned char mark)
{
    o[0] = 0x80; o[1] = 96;
    o[2] = (unsigned char)(seq >> 8); o[3] = (unsigned char)seq;
    o[4] = (unsigned char)(ts >> 24); o[5] = (unsigned char)(ts >> 16);
    o[6] = (unsigned char)(ts >> 8);  o[7] = (unsigned char)ts;
    o[8] = 0; o[9] = 0; o[10] = 0; o[11] = 1;             /* SSRC */
    o[12] = mark; o[13] = 0; o[14] = 0; o[15] = 0;
    return 16;
}

int main(void)
{
    struct vmock vm; struct amock am;
    struct cp_app app;
    struct cp_app_backend backend;
    struct cp_video_sink vs;
    struct cp_audio_sink as;
    struct cp_session *s;

    memset(&vm, 0, sizeof vm); memset(&am, 0, sizeof am);
    backend.context = NULL;
    backend.start = be_g; backend.stop = be_g; backend.promote = be_g;
    backend.acquire = be_r; backend.release = be_r;
    cp_app_init(&app, &backend, 0);

    vs.user = &vm; vs.configure = v_cfg; vs.feed = v_feed; vs.reset = v_reset;
    as.user = &am; as.configure = a_cfg; as.feed = a_feed; as.reset = a_reset;

    /* 1. create; missing decoder is rejected */
    s = cp_session_create(&app, keyfn, NULL, now_fn, NULL, &vs, &as);
    assert(s);
    assert(cp_session_create(&app, keyfn, NULL, now_fn, NULL, NULL, &as) == NULL);
    printf("  session creates; missing decoder rejected\n");

    /* 2. screen stream opens and routes bytes safely */
    assert(cp_session_open_stream(s, 110, 1, 0, 0, 0) == 0);
    {
        unsigned char junk[200]; int r;
        memset(junk, 0, sizeof junk);
        r = cp_session_feed_video(s, junk, sizeof junk);
        assert(r == AV_OK || r == AV_EPARSE);
    }
    assert(cp_session_take_keyframe_request(s) == 0);
    printf("  stream 110 opens; video bytes route safely\n");

    /* 3. audio stream routes to the sink */
    assert(cp_session_open_stream(s, 102, 0, AU_CODEC_AAC_LC, 48000, 2) == 0);
    assert(am.cfg == 1);
    {
        unsigned char p[16]; int n = make_rtp(p, 0, 777, 0x42);
        assert(cp_session_feed_audio(s, 102, p, (size_t)n) == AU_OK);
        assert(am.feed == 1 && am.last_ts == 777 && am.last_first == 0x42);
    }
    /* an unopened stream type is rejected, not routed */
    {
        unsigned char p[16]; int n = make_rtp(p, 0, 1, 0);
        assert(cp_session_feed_audio(s, 101, p, (size_t)n) < 0);
    }
    printf("  audio routes to sink; unopened stream rejected\n");

    /* 4. mic uplink builds RTP; too-small buffer rejected */
    assert(cp_session_open_mic(s, 96, 0x1234) == 0);
    {
        unsigned char frame[4] = { 0xAA, 0, 0, 0 }, out[64];
        assert(cp_session_mic_packet(s, frame, 4, 555, out, (int)sizeof out) == 16);
        assert(cp_session_mic_packet(s, frame, 4, 555, out, 10) < 0);
    }
    printf("  mic uplink builds RTP\n");

    /* 5. closing stream 100 tears down both its receiver and its mic uplink */
    assert(cp_session_open_stream(s, 100, 2, AU_CODEC_AAC_ELD, 24000, 1) == 0);
    cp_session_close_stream(s, 100);
    {
        unsigned char p[16]; int n = make_rtp(p, 0, 1, 0);
        unsigned char frame[4] = { 1, 0, 0, 0 }, out[64];
        assert(cp_session_feed_audio(s, 100, p, (size_t)n) < 0);          /* rx gone */
        assert(cp_session_mic_packet(s, frame, 4, 0, out, (int)sizeof out) < 0); /* mic gone */
    }
    printf("  closing stream 100 drops its receiver and mic\n");

    /* 6. reopening a stream type replaces it */
    assert(cp_session_open_stream(s, 102, 0, AU_CODEC_AAC_LC, 48000, 2) == 0);
    {
        unsigned char p[16]; int n = make_rtp(p, 1, 888, 0x55);
        assert(cp_session_feed_audio(s, 102, p, (size_t)n) == AU_OK);
    }
    printf("  reopen replaces a stream\n");

    /* 7. closing stream 110 tears down video */
    cp_session_close_stream(s, 110);
    {
        unsigned char junk[4] = { 0, 0, 0, 0 };
        assert(cp_session_feed_video(s, junk, 4) < 0);
    }
    printf("  closing stream 110 tears down video\n");

    cp_session_destroy(s);
    printf("airplay_session self-test OK\n");
    return 0;
}
