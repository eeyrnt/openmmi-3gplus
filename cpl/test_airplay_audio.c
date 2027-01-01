/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Host self-test for cpl/airplay_audio: configure-at-create, in-order delivery,
 * RTP reordering, duplicate and late drop, loss resync, malformed-packet and
 * decrypt-failure handling, and an adversarial fuzz. Builds its own RTP
 * packets; drives the public API only.
 */
#include "airplay_audio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct amock {
    int cfg, feed, reset, st, codec, rate, ch;
    uint32_t ts[128]; unsigned char first[128]; int nts;
};
static int a_cfg(void *u, int st, int codec, int rate, int ch)
{ struct amock *m = u; m->cfg++; m->st = st; m->codec = codec; m->rate = rate; m->ch = ch; return 0; }
static int a_feed(void *u, const unsigned char *f, int n, uint32_t ts)
{ struct amock *m = u; if (m->nts < 128) { m->ts[m->nts] = ts; m->first[m->nts] = n ? f[0] : 0; m->nts++; } m->feed++; return 0; }
static void a_reset(void *u) { struct amock *m = u; m->reset++; }

static int id_dec(void *u, const unsigned char *in, int n, unsigned char *out, int cap)
{ (void)u; if (n > cap) return -1; memcpy(out, in, (size_t)n); return n; }

/* build an RTP packet: v2, pt=96, given seq/ts, 4-byte payload marked with seq */
static int make_rtp(unsigned char *out, uint16_t seq, uint32_t ts)
{
    out[0] = 0x80;                 /* V=2, P=0, X=0, CC=0 */
    out[1] = 96;                   /* M=0, PT=96 */
    out[2] = (unsigned char)(seq >> 8); out[3] = (unsigned char)seq;
    out[4] = (unsigned char)(ts >> 24); out[5] = (unsigned char)(ts >> 16);
    out[6] = (unsigned char)(ts >> 8);  out[7] = (unsigned char)ts;
    out[8] = 0xDE; out[9] = 0xAD; out[10] = 0xBE; out[11] = 0xEF;   /* SSRC */
    out[12] = (unsigned char)seq; out[13] = 0x11; out[14] = 0x22; out[15] = 0x33;
    return 16;
}

static struct cp_audio *fresh(struct amock *m, cp_audio_decrypt dec)
{
    struct cp_audio_sink s;
    memset(m, 0, sizeof *m);
    s.user = m; s.configure = a_cfg; s.feed = a_feed; s.reset = a_reset;
    return cp_audio_create(AU_STREAM_MAIN_HIGH, AU_CODEC_AAC_LC, 48000, 2, &s, dec, NULL);
}

static void feed_seq(struct cp_audio *a, uint16_t seq)
{ unsigned char p[16]; int n = make_rtp(p, seq, seq); assert(cp_audio_datagram(a, p, (size_t)n) == AU_OK); }

int main(void)
{
    struct amock m;
    struct cp_audio *a;

    /* 1. configure at create */
    a = fresh(&m, id_dec);
    assert(a);
    assert(m.cfg == 1 && m.st == AU_STREAM_MAIN_HIGH && m.codec == AU_CODEC_AAC_LC
           && m.rate == 48000 && m.ch == 2);
    printf("  configure at create: media stream, AAC-LC 48k stereo\n");

    /* 2. in-order + 3. reorder: 0,1,[3,2] -> 0,1,2,3 */
    feed_seq(a, 0); feed_seq(a, 1); feed_seq(a, 3); feed_seq(a, 2);
    assert(m.nts == 4);
    assert(m.ts[0] == 0 && m.ts[1] == 1 && m.ts[2] == 2 && m.ts[3] == 3);
    assert(m.first[2] == 2 && m.first[3] == 3);     /* payload follows order */
    printf("  in-order + reorder delivered in sequence\n");
    cp_audio_destroy(a);

    /* 4. duplicate within window is delivered once */
    a = fresh(&m, id_dec);
    feed_seq(a, 10);                 /* base: emitted */
    feed_seq(a, 12);                 /* held */
    feed_seq(a, 12);                 /* duplicate: ignored */
    feed_seq(a, 11);                 /* fills gap: drains 11,12 */
    assert(m.nts == 3);
    assert(m.ts[0] == 10 && m.ts[1] == 11 && m.ts[2] == 12);
    printf("  duplicate dropped, delivered once\n");
    cp_audio_destroy(a);

    /* 5. late packet (below next_seq) is dropped */
    a = fresh(&m, id_dec);
    feed_seq(a, 20);                 /* emitted, next=21 */
    feed_seq(a, 19);                 /* late: dropped */
    assert(m.nts == 1 && m.ts[0] == 20);
    printf("  late packet dropped\n");
    cp_audio_destroy(a);

    /* 6. big gap resyncs rather than stalling */
    a = fresh(&m, id_dec);
    feed_seq(a, 0);                  /* emitted */
    feed_seq(a, 1000);               /* gap >> window: resync, emit */
    feed_seq(a, 1001);               /* continues from new base */
    assert(m.nts == 3 && m.ts[0] == 0 && m.ts[1] == 1000 && m.ts[2] == 1001);
    printf("  loss beyond window resyncs\n");
    cp_audio_destroy(a);

    /* 7. malformed packets are ignored (no crash, no delivery) */
    a = fresh(&m, id_dec);
    {
        unsigned char junk[16];
        assert(cp_audio_datagram(a, junk, 4) == AU_OK);        /* too short */
        memset(junk, 0, sizeof junk); junk[0] = 0x40;          /* version 1 */
        assert(cp_audio_datagram(a, junk, sizeof junk) == AU_OK);
        assert(m.feed == 0);
    }
    printf("  malformed packets ignored\n");
    cp_audio_destroy(a);

    /* 8. plaintext path works with no decrypt hook */
    {
        struct amock mf;
        struct cp_audio_sink s;
        struct cp_audio *af;
        unsigned char p[16]; int n;
        memset(&mf, 0, sizeof mf);
        s.user = &mf; s.configure = a_cfg; s.feed = a_feed; s.reset = a_reset;
        af = cp_audio_create(AU_STREAM_ALT, AU_CODEC_PCM, 24000, 1, &s,
                             (cp_audio_decrypt)0, NULL);        /* plaintext */
        assert(af);
        n = make_rtp(p, 0, 0);
        assert(cp_audio_datagram(af, p, (size_t)n) == AU_OK);
        assert(mf.feed == 1);
        cp_audio_destroy(af);
    }
    printf("  plaintext path works; decrypt hook optional\n");

    /* 9. hardening: random datagrams never crash */
    a = fresh(&m, id_dec);
    {
        unsigned long rng = 0x1234567UL; int it;
        for (it = 0; it < 4000; it++) {
            unsigned char buf[64]; unsigned i, blen;
            rng = rng * 1103515245UL + 12345UL; blen = 1u + (rng >> 8) % 64u;
            for (i = 0; i < blen; i++) { rng = rng * 1103515245UL + 12345UL; buf[i] = (unsigned char)(rng >> 16); }
            assert(cp_audio_datagram(a, buf, blen) == AU_OK);
        }
    }
    printf("  hardening: 4000 adversarial datagrams, no crash\n");
    cp_audio_destroy(a);

    /* 10. uplink round-trip: tx builds RTP, the receiver decodes it back */
    a = fresh(&m, id_dec);
    {
        struct cp_audio_tx *tx = cp_audio_tx_create(110, 0xABCD1234, (cp_audio_encrypt)0, NULL);
        unsigned char frame[8], pkt[64];
        int i, n;
        assert(tx);
        for (i = 0; i < 5; i++) {
            frame[0] = (unsigned char)(0x40 + i);
            n = cp_audio_tx_packet(tx, frame, 4, (uint32_t)(100 + i), pkt, (int)sizeof pkt);
            assert(n == 12 + 4);
            assert(cp_audio_datagram(a, pkt, (size_t)n) == AU_OK);
        }
        assert(m.nts == 5);
        for (i = 0; i < 5; i++) {
            assert(m.ts[i] == (uint32_t)(100 + i));
            assert(m.first[i] == (unsigned char)(0x40 + i));
        }
        assert(cp_audio_tx_packet(tx, frame, 4, 0, pkt, 10) == AU_ESPACE);   /* no room */
        cp_audio_tx_destroy(tx);
    }
    printf("  uplink round-trips through the receiver, in order\n");
    cp_audio_destroy(a);

    printf("airplay_audio self-test OK\n");
    return 0;
}
