/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test for cpl/airplay_video: feeds synthetic screen-stream (110)
 * messages through the pipeline and checks framing, the avcC->Annex-B config,
 * SPS geometry, the keyframe gate, IDR SPS/PPS prepend, keyframe-request on a
 * decode failure, keepalive handling, and split (reassembled) delivery.
 * Builds its own SPS/avcC/frames; drives the public API only; no network.
 */
#include "airplay_video.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* ---- tiny bit writer, to hand-build an 800x480 Baseline SPS RBSP ---- */
typedef struct { unsigned char b[64]; int bit; } BW;
static void wb(BW *w, unsigned v, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--) {
        if ((v >> i) & 1u) w->b[w->bit >> 3] |= (unsigned char)(0x80u >> (w->bit & 7));
        w->bit++;
    }
}
static void wue(BW *w, unsigned v)
{
    unsigned code = v + 1u, t = code; int n = 0, i;
    while (t > 1u) { t >>= 1; n++; }
    for (i = 0; i < n; i++) wb(w, 0u, 1);
    wb(w, code, n + 1);
}

/* wrap an RBSP as a NAL: header byte + emulation-prevention escaping */
static int to_nal(unsigned char hdr, const unsigned char *rbsp, int rlen,
                  unsigned char *out)
{
    int o = 0, i, z = 0;
    out[o++] = hdr;
    for (i = 0; i < rlen; i++) {
        unsigned char x = rbsp[i];
        if (z >= 2 && x <= 3) { out[o++] = 3; z = 0; }
        out[o++] = x;
        z = (x == 0) ? z + 1 : 0;
    }
    return o;
}

/* build an 800x480, Baseline, frame_mbs_only, no-crop SPS NAL into out */
static int make_sps(unsigned char *out)
{
    BW w; int rlen;
    memset(&w, 0, sizeof w);
    wb(&w, 66u, 8);            /* profile_idc = Baseline */
    wb(&w, 0u, 8);             /* constraint flags + reserved */
    wb(&w, 30u, 8);            /* level_idc = 3.0 */
    wue(&w, 0u);               /* sps_id */
    wue(&w, 0u);               /* log2_max_frame_num_minus4 */
    wue(&w, 0u);               /* pic_order_cnt_type */
    wue(&w, 0u);               /* log2_max_pic_order_cnt_lsb_minus4 */
    wue(&w, 1u);               /* max_num_ref_frames */
    wb(&w, 0u, 1);             /* gaps_in_frame_num */
    wue(&w, 49u);              /* pic_width_in_mbs_minus1  -> 50*16 = 800 */
    wue(&w, 29u);              /* pic_height_in_map_units_minus1 -> 30*16 = 480 */
    wb(&w, 1u, 1);             /* frame_mbs_only_flag */
    wb(&w, 0u, 1);             /* direct_8x8_inference_flag */
    wb(&w, 0u, 1);             /* frame_cropping_flag */
    wb(&w, 0u, 1);             /* vui_parameters_present_flag */
    wb(&w, 1u, 1);             /* rbsp_stop_one_bit */
    while (w.bit & 7) wb(&w, 0u, 1);
    rlen = w.bit >> 3;
    return to_nal(0x67, w.b, rlen, out);     /* SPS NAL (type 7, ref_idc 3) */
}

/* avcC record: version 1, 4-byte NAL length, one SPS, one PPS */
static int make_avcc(unsigned char *out)
{
    unsigned char sps[64]; int sl, o = 0;
    static const unsigned char pps[4] = { 0x68, 0xCE, 0x3C, 0x80 };
    sl = make_sps(sps);
    out[o++] = 1; out[o++] = sps[1]; out[o++] = 0; out[o++] = 30;
    out[o++] = 0xFF;                         /* lengthSizeMinusOne = 3 */
    out[o++] = 0xE1;                         /* numSPS = 1 */
    out[o++] = (unsigned char)(sl >> 8); out[o++] = (unsigned char)sl;
    memcpy(out + o, sps, (size_t)sl); o += sl;
    out[o++] = 1;                            /* numPPS = 1 */
    out[o++] = 0; out[o++] = sizeof pps;
    memcpy(out + o, pps, sizeof pps); o += (int)sizeof pps;
    return o;
}

/* one AVCC access unit (4-byte BE length + nal) */
static int make_frame(unsigned char *out, const unsigned char *nal, int n)
{
    out[0] = 0; out[1] = 0; out[2] = (unsigned char)(n >> 8); out[3] = (unsigned char)n;
    memcpy(out + 4, nal, (size_t)n);
    return 4 + n;
}

/* ---- mock decoder sink ---- */
struct mock {
    int cfg_calls, feed_calls, reset_calls;
    int codec, w, h, cfg_len, au_len, last_idr, fail;
    unsigned char cfg[512], au[4096];
};
static int m_cfg(void *u, int codec, int w, int h, const unsigned char *c, int n)
{
    struct mock *m = u; m->cfg_calls++; m->codec = codec; m->w = w; m->h = h;
    m->cfg_len = n; if (n <= (int)sizeof m->cfg) memcpy(m->cfg, c, (size_t)n);
    return 0;
}
static int m_feed(void *u, const unsigned char *a, int n, int idr)
{
    struct mock *m = u; m->feed_calls++; m->au_len = n; m->last_idr = idr;
    if (n <= (int)sizeof m->au) memcpy(m->au, a, (size_t)n);
    return m->fail ? -1 : 0;
}
static void m_reset(void *u) { struct mock *m = u; m->reset_calls++; }

/* identity decrypt: exercises the opcode-0 hook path */
static int id_dec(void *u, const unsigned char *in, int n, unsigned char *out, int cap)
{
    (void)u; if (n > cap) return -1; memcpy(out, in, (size_t)n); return n;
}

static int startcode(const unsigned char *p)
{
    return p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 1;
}

/* build a 128-byte header + body and feed it (header and body split, to also
 * exercise reassembly) */
static void send(struct cp_video *c, unsigned op, const unsigned char *body, unsigned blen)
{
    unsigned char h[128];
    memset(h, 0, sizeof h);
    h[0] = blen & 0xff; h[1] = (blen >> 8) & 0xff; h[2] = (blen >> 16) & 0xff; h[3] = (blen >> 24) & 0xff;
    h[4] = op & 0xff;
    assert(cp_video_feed(c, h, sizeof h) == AV_OK);
    assert(cp_video_feed(c, body, blen) == AV_OK);
}

int main(void)
{
    unsigned char avcc[256], fbuf[128];
    unsigned char idr[6] = { 0x65, 0x88, 0x84, 0x21, 0x0A, 0x00 };
    unsigned char pfr[5] = { 0x41, 0x9A, 0x12, 0x34, 0x00 };
    int al, fl, cfg_len;
    struct mock m;
    struct cp_video *c;

    memset(&m, 0, sizeof m);
    struct cp_video_sink sink = { &m, m_cfg, m_feed, m_reset };
    c = cp_video_create(&sink, id_dec, NULL);
    assert(c);

    /* 1. config -> configure once, H264, 800x480, Annex-B config */
    al = make_avcc(avcc);
    send(c, 1u, avcc, (unsigned)al);
    assert(m.cfg_calls == 1);
    assert(m.codec == AV_CODEC_H264);
    assert(m.w == 800 && m.h == 480);
    assert(startcode(m.cfg));
    assert(m.cfg[4] == 0x67);                /* SPS NAL after the start code */
    cfg_len = m.cfg_len;
    printf("  config: 800x480, cfg %d bytes, SPS+PPS Annex-B ok\n", cfg_len);

    /* 2. P frame before any IDR: dropped by the keyframe gate */
    fl = make_frame(fbuf, pfr, (int)sizeof pfr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 0);
    printf("  keyframe gate drops P before first IDR\n");

    /* 3. IDR: fed, flagged IDR, SPS/PPS prepended (AU starts with config) */
    fl = make_frame(fbuf, idr, (int)sizeof idr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 1);
    assert(m.last_idr == 1);
    assert(m.au_len > cfg_len);
    assert(memcmp(m.au, m.cfg, (size_t)cfg_len) == 0);   /* config prepended */
    assert(startcode(m.au + cfg_len));                   /* then the IDR NAL */
    assert(m.au[cfg_len + 4] == 0x65);
    printf("  IDR fed with SPS/PPS prepended (%d bytes)\n", m.au_len);

    /* 4. P after IDR: fed, not IDR */
    fl = make_frame(fbuf, pfr, (int)sizeof pfr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 2);
    assert(m.last_idr == 0);
    assert(startcode(m.au) && m.au[4] == 0x41);          /* P NAL, no config */
    printf("  P after IDR fed as inter frame\n");

    /* 5. decoder reports failure -> keyframe requested + gate re-armed */
    m.fail = 1;
    fl = make_frame(fbuf, pfr, (int)sizeof pfr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 3);
    assert(cp_video_take_keyframe_request(c) == 1);
    assert(cp_video_take_keyframe_request(c) == 0);      /* cleared */
    m.fail = 0;
    fl = make_frame(fbuf, pfr, (int)sizeof pfr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 3);                           /* P dropped: re-armed */
    fl = make_frame(fbuf, idr, (int)sizeof idr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 4 && m.last_idr == 1);        /* IDR recovers */
    printf("  decode failure requests keyframe, gate recovers on next IDR\n");

    /* 6. keepalive opcode: ignored, no sink calls */
    {
        int before = m.feed_calls + m.cfg_calls;
        unsigned char ka[4] = { 0, 0, 0, 0 };
        send(c, 2u, ka, (unsigned)sizeof ka);
        assert(m.feed_calls + m.cfg_calls == before);
    }
    printf("  keepalive ignored\n");

    /* 7. reset clears config/gate and notifies the sink */
    cp_video_reset(c);
    assert(m.reset_calls == 1);
    fl = make_frame(fbuf, pfr, (int)sizeof pfr);
    send(c, 0u, fbuf, (unsigned)fl);
    assert(m.feed_calls == 4);                           /* dropped: unconfigured */
    printf("  reset drops frames until reconfigured\n");

    /* 8. ForceKeyFrame command framer */
    {
        unsigned char kf[128];
        int kl = cp_video_build_keyframe_request(kf, (int)sizeof kf);
        assert(kl == 128);
        assert(kf[0] == 0 && kf[1] == 0 && kf[2] == 0 && kf[3] == 0);   /* body len 0 */
        assert(kf[4] == 3 && kf[5] == 0 && kf[6] == 0 && kf[7] == 0);   /* opcode 3 */
        assert(cp_video_build_keyframe_request(kf, 100) == AV_ESPACE);
        printf("  ForceKeyFrame command framer ok\n");
    }

    /* 9. hardening: malformed/adversarial input must never crash, must stay
     *    bounded, and must not drive the sink with junk */
    {
        struct mock mf;
        struct cp_video *cf;
        unsigned long rng = 0xC0FFEEUL;
        int it;
        memset(&mf, 0, sizeof mf);
        {
            struct cp_video_sink sf = { &mf, m_cfg, m_feed, m_reset };
            cf = cp_video_create(&sf, id_dec, NULL);
        }
        assert(cf);

        /* an absurd body length is rejected, not allocated */
        {
            unsigned char bad[128];
            memset(bad, 0, sizeof bad);
            bad[0] = 0xff; bad[1] = 0xff; bad[2] = 0xff; bad[3] = 0xff;
            assert(cp_video_feed(cf, bad, sizeof bad) == AV_EPARSE);
        }
        /* truncated config (numSPS=1, no SPS bytes) -> parse error, no configure */
        {
            unsigned char h[128], cfg[7] = { 1, 66, 0, 30, 0xFF, 0xE1, 0 };
            int before = mf.cfg_calls;
            memset(h, 0, sizeof h); h[0] = 7; h[4] = 1;
            assert(cp_video_feed(cf, h, sizeof h) == AV_OK);
            assert(cp_video_feed(cf, cfg, sizeof cfg) == AV_EPARSE);
            assert(mf.cfg_calls == before);
        }
        /* random messages, random opcodes, split delivery */
        for (it = 0; it < 4000; it++) {
            unsigned char hdr[128], body[256];
            unsigned blen, op, i, off; int r1, r2, r3;
            rng = rng * 1103515245UL + 12345UL; blen = (rng >> 8) % 200u;
            rng = rng * 1103515245UL + 12345UL; op   = (rng >> 8) % 6u;
            for (i = 0; i < blen; i++) { rng = rng * 1103515245UL + 12345UL; body[i] = (unsigned char)(rng >> 16); }
            memset(hdr, 0, sizeof hdr);
            hdr[0] = (unsigned char)blen; hdr[1] = (unsigned char)(blen >> 8);
            hdr[4] = (unsigned char)op;
            rng = rng * 1103515245UL + 12345UL; off = 1u + (rng >> 8) % 127u;
            r1 = cp_video_feed(cf, hdr, off);
            r2 = cp_video_feed(cf, hdr + off, (size_t)(128u - off));
            r3 = blen ? cp_video_feed(cf, body, blen) : AV_OK;
            assert(r1 == AV_OK);
            assert(r2 == AV_OK || r2 == AV_EPARSE);
            assert(r3 == AV_OK || r3 == AV_EPARSE);
        }
        cp_video_destroy(cf);
        printf("  hardening: 4000 adversarial messages, bounded, no crash\n");
    }

    cp_video_destroy(c);
    printf("airplay_video self-test OK\n");
    return 0;
}
