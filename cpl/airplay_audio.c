/* SPDX-License-Identifier: GPL-3.0-only
 * See airplay_audio.h. RTP depacketizer with a bounded reorder window.
 *
 * RTP (RFC 3550) fixed header, 12 bytes: V(2) P X CC(4) | M PT(7) |
 * sequence(16 BE) | timestamp(32 BE) | SSRC(32 BE), then CC CSRC words and an
 * optional extension. The payload is one audio frame (raw AAC/Opus/LPCM for the
 * configured codec). UDP reorders and duplicates, so we buffer a small window,
 * emit in sequence, and drop late/duplicate packets. */
#include "airplay_audio.h"
#include <stdlib.h>
#include <string.h>

#define AU_WIN 16                 /* reorder window (power of two) */
#define AU_MASK (AU_WIN - 1)
/* ponytail: a fixed 16-packet reorder window with drop-on-loss, no PLC/jitter
 * smoothing. Fine for a short LAN-like USB link; add a play-clock jitter buffer
 * and loss concealment if underruns show up on the car. */

struct au_slot { int present; uint16_t seq; uint32_t ts; uint8_t *buf; int cap, len; };

struct cp_audio {
    struct cp_audio_sink sink;
    cp_audio_decrypt     decrypt;
    void                *decrypt_user;
    int stream_type, codec, rate, channels;
    int have_base;
    uint16_t next_seq;
    struct au_slot slot[AU_WIN];
    uint8_t *pt; int pt_cap;      /* decrypt scratch */
};

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p)
{ return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static int grow(uint8_t **buf, int *cap, int need)
{
    int nc; uint8_t *nb;
    if (*cap >= need) return 0;
    nc = *cap ? *cap : 256;
    while (nc < need) nc <<= 1;
    nb = (uint8_t *)realloc(*buf, (size_t)nc);
    if (!nb) return AU_ENOMEM;
    *buf = nb; *cap = nc;
    return 0;
}

struct cp_audio *cp_audio_create(int stream_type, int codec, int sample_rate, int channels,
                                 const struct cp_audio_sink *sink,
                                 cp_audio_decrypt decrypt, void *decrypt_user)
{
    struct cp_audio *a;
    if (!sink || !sink->configure || !sink->feed) return NULL;
    a = (struct cp_audio *)calloc(1, sizeof *a);
    if (!a) return NULL;
    a->sink = *sink;
    a->decrypt = decrypt;
    a->decrypt_user = decrypt_user;
    a->stream_type = stream_type; a->codec = codec;
    a->rate = sample_rate; a->channels = channels;
    if (a->sink.configure(a->sink.user, stream_type, codec, sample_rate, channels)) {
        free(a);
        return NULL;
    }
    return a;
}

static void clear_slots(struct cp_audio *a)
{
    int i;
    for (i = 0; i < AU_WIN; i++) a->slot[i].present = 0;
}

void cp_audio_reset(struct cp_audio *a)
{
    if (!a) return;
    clear_slots(a);
    a->have_base = 0;
    if (a->sink.reset) a->sink.reset(a->sink.user);
}

void cp_audio_destroy(struct cp_audio *a)
{
    int i;
    if (!a) return;
    for (i = 0; i < AU_WIN; i++) free(a->slot[i].buf);
    free(a->pt);
    free(a);
}

/* drain contiguous in-order packets to the sink */
static void drain(struct cp_audio *a)
{
    for (;;) {
        struct au_slot *s = &a->slot[a->next_seq & AU_MASK];
        if (!s->present || s->seq != a->next_seq) break;
        a->sink.feed(a->sink.user, s->buf, s->len, s->ts);
        s->present = 0;
        a->next_seq++;
    }
}

static int store(struct cp_audio *a, uint16_t seq, uint32_t ts, const uint8_t *f, int n)
{
    struct au_slot *s = &a->slot[seq & AU_MASK];
    if (s->present && s->seq == seq) return 0;      /* duplicate already buffered */
    if (grow(&s->buf, &s->cap, n ? n : 1)) return AU_ENOMEM;
    memcpy(s->buf, f, (size_t)n);
    s->len = n; s->seq = seq; s->ts = ts; s->present = 1;
    return 0;
}

int cp_audio_datagram(struct cp_audio *a, const uint8_t *pkt, size_t len)
{
    unsigned cc, x, hlen;
    uint16_t seq; uint32_t ts;
    const uint8_t *pay; int plen; int16_t d;
    const uint8_t *frame; int flen;

    if (!a) return AU_EPARSE;
    if (len < 12 || (pkt[0] >> 6) != 2u) return AU_OK;     /* not RTP v2: ignore */
    cc = pkt[0] & 0x0fu;
    x  = (pkt[0] >> 4) & 1u;
    hlen = 12u + cc * 4u;
    if (len < hlen) return AU_OK;
    if (x) {                                               /* extension header */
        if (len < hlen + 4u) return AU_OK;
        hlen += 4u + (unsigned)be16(pkt + hlen + 2) * 4u;
        if (len < hlen) return AU_OK;
    }
    seq = be16(pkt + 2);
    ts  = be32(pkt + 4);
    pay = pkt + hlen;
    plen = (int)(len - hlen);

    if (a->decrypt) {
        int pl;
        if (grow(&a->pt, &a->pt_cap, plen ? plen : 1)) return AU_ENOMEM;
        pl = a->decrypt(a->decrypt_user, pay, plen, a->pt, a->pt_cap);
        if (pl < 0) return AU_OK;                          /* bad auth: drop */
        frame = a->pt; flen = pl;
    } else {
        frame = pay; flen = plen;
    }

    if (!a->have_base) { a->have_base = 1; a->next_seq = seq; }
    d = (int16_t)(seq - a->next_seq);
    if (d < 0) return AU_OK;                                /* late or duplicate */
    if (d >= AU_WIN) {                                      /* big gap: resync */
        clear_slots(a);
        a->next_seq = seq;
    }
    if (store(a, seq, ts, frame, flen)) return AU_ENOMEM;
    drain(a);
    return AU_OK;
}

/* ---- uplink ------------------------------------------------------------ */

struct cp_audio_tx {
    int payload_type;
    uint32_t ssrc;
    uint16_t seq;
    cp_audio_encrypt enc;
    void *enc_user;
    uint8_t *scratch; int scratch_cap;
};

struct cp_audio_tx *cp_audio_tx_create(int payload_type, uint32_t ssrc,
                                       cp_audio_encrypt encrypt, void *encrypt_user)
{
    struct cp_audio_tx *t = (struct cp_audio_tx *)calloc(1, sizeof *t);
    if (!t) return NULL;
    t->payload_type = payload_type & 0x7f;
    t->ssrc = ssrc;
    t->enc = encrypt;
    t->enc_user = encrypt_user;
    return t;
}

void cp_audio_tx_destroy(struct cp_audio_tx *t)
{
    if (!t) return;
    free(t->scratch);
    free(t);
}

int cp_audio_tx_packet(struct cp_audio_tx *t, const uint8_t *frame, int frame_len,
                       uint32_t rtp_ts, uint8_t *out, int out_cap)
{
    const uint8_t *pay = frame; int plen = frame_len;
    if (!t || frame_len < 0) return AU_EPARSE;
    if (t->enc) {
        int c;
        /* ciphertext may carry a tag; give the hook frame_len + 64 of room */
        if (grow(&t->scratch, &t->scratch_cap, frame_len + 64)) return AU_ENOMEM;
        c = t->enc(t->enc_user, frame, frame_len, t->scratch, t->scratch_cap);
        if (c < 0) return c;
        pay = t->scratch; plen = c;
    }
    if (out_cap < 12 + plen) return AU_ESPACE;
    out[0] = 0x80;                              /* V=2, P=0, X=0, CC=0 */
    out[1] = (uint8_t)t->payload_type;          /* M=0 */
    wr16(out + 2, t->seq++);
    wr32(out + 4, rtp_ts);
    wr32(out + 8, t->ssrc);
    memcpy(out + 12, pay, (size_t)plen);
    return 12 + plen;
}
