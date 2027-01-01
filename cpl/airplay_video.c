/* SPDX-License-Identifier: GPL-3.0-only
 *
 * cpl/airplay_video -- see airplay_video.h.
 *
 * Framing and model follow the public upstream receivers (e.g. the GPL-3.0
 * AllPlay docs): screen stream 110, a 128-byte transport header carrying a
 * little-endian body length and opcode, opcode 0 = encrypted H.264 access
 * unit, 1 = plaintext avcC config, 2 = keepalive; avcC NAL-length framing is
 * converted to Annex-B; SPS/PPS are repeated before each IDR; a keyframe gate
 * drops inter frames until an IDR arrives ("no recovery without an IDR"). No
 * code is copied from those projects -- this is an independent implementation.
 */
#include "airplay_video.h"
#include "sps_gate.h"
#include <stdlib.h>
#include <string.h>

#define AV_HDR          128u   /* screen-stream transport header length */
#define AV_OFF_BODYLEN  0u     /* u32LE body length within the header */
#define AV_OFF_OPCODE   4u     /* u32LE opcode within the header */
/* ponytail: AV_HDR and these two offsets come from the public framing docs;
 * the remaining header bytes are reserved here. Confirm the exact offsets
 * against a live stream-110 capture during on-car bring-up before trusting
 * byte positions -- a wrong offset is a one-constant fix. */

#define AV_OP_FRAME     0u     /* encrypted H.264 access unit */
#define AV_OP_CONFIG    1u     /* plaintext avcC (SPS/PPS) */
#define AV_OP_KEEPALIVE 2u
#define AV_OP_FORCEKEY  3u     /* ForceKeyFrame request (receiver -> phone) */

#define AV_MAX_MSG   (4u * 1024u * 1024u)  /* reject absurd body lengths */
#define AV_CFG_CAP   512                   /* Annex-B SPS+PPS is tiny */

struct cp_video {
    struct cp_video_sink sink;
    cp_video_decrypt     decrypt;
    void                *decrypt_user;
    uint8_t *in;  size_t in_len, in_cap;    /* reassembly buffer */
    uint8_t *pt;  size_t pt_cap;            /* decrypted-frame scratch */
    uint8_t *au;  size_t au_cap;            /* Annex-B access-unit scratch */
    uint8_t  cfg[AV_CFG_CAP];               /* Annex-B SPS+PPS to prepend */
    int cfg_len;
    int length_size;                        /* avcC NAL length prefix (1..4) */
    int configured;
    int armed;                              /* 1 => waiting for an IDR */
    int kf_req;                             /* 1 => caller should ForceKeyFrame */
};

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t be_n(const uint8_t *p, int n)
{
    uint32_t v = 0; int i;
    for (i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

static int grow(uint8_t **buf, size_t *cap, size_t need)
{
    size_t nc; uint8_t *nb;
    if (*cap >= need) return 0;
    nc = *cap ? *cap : 256u;
    while (nc < need) nc <<= 1;
    nb = (uint8_t *)realloc(*buf, nc);
    if (!nb) return AV_ENOMEM;
    *buf = nb; *cap = nc;
    return 0;
}

struct cp_video *cp_video_create(const struct cp_video_sink *sink,
                                 cp_video_decrypt decrypt, void *decrypt_user)
{
    struct cp_video *c;
    if (!sink || !sink->configure || !sink->feed) return NULL;
    c = (struct cp_video *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->sink = *sink;
    c->decrypt = decrypt;
    c->decrypt_user = decrypt_user;
    c->length_size = 4;
    return c;
}

void cp_video_destroy(struct cp_video *c)
{
    if (!c) return;
    free(c->in); free(c->pt); free(c->au);
    free(c);
}

void cp_video_reset(struct cp_video *c)
{
    if (!c) return;
    c->in_len = 0; c->configured = 0; c->armed = 0; c->kf_req = 0;
    c->cfg_len = 0; c->length_size = 4;
    if (c->sink.reset) c->sink.reset(c->sink.user);
}

int cp_video_take_keyframe_request(struct cp_video *c)
{
    int r;
    if (!c) return 0;
    r = c->kf_req; c->kf_req = 0;
    return r;
}

int cp_video_build_keyframe_request(uint8_t *out, int out_cap)
{
    if (!out || out_cap < (int)AV_HDR) return AV_ESPACE;
    memset(out, 0, AV_HDR);                 /* body length 0 (LE32) */
    out[AV_OFF_OPCODE] = (uint8_t)AV_OP_FORCEKEY;   /* opcode 3, LE32 low byte */
    return (int)AV_HDR;
}

/* append one Annex-B NAL (00 00 00 01 start code + bytes) at *o, growing au */
static int au_put_nal(struct cp_video *c, size_t *o, const uint8_t *nal, size_t n)
{
    if (grow(&c->au, &c->au_cap, *o + 4 + n)) return AV_ENOMEM;
    c->au[*o + 0] = 0; c->au[*o + 1] = 0; c->au[*o + 2] = 0; c->au[*o + 3] = 1;
    memcpy(c->au + *o + 4, nal, n);
    *o += 4 + n;
    return 0;
}

static int on_config(struct cp_video *c, const uint8_t *b, size_t n)
{
    size_t p, o = 0; int i, nsps, npps, w = 0, h = 0, have_sps = 0;

    if (n < 7 || b[0] != 1) return AV_EPARSE;
    c->length_size = (b[4] & 3) + 1;
    nsps = b[5] & 0x1f;
    p = 6;
    for (i = 0; i < nsps; i++) {
        size_t l;
        if (p + 2 > n) return AV_EPARSE;
        l = be_n(b + p, 2); p += 2;
        if (p + l > n) return AV_EPARSE;
        if (o + 4 + l > (size_t)AV_CFG_CAP) return AV_ESPACE;
        c->cfg[o] = 0; c->cfg[o + 1] = 0; c->cfg[o + 2] = 0; c->cfg[o + 3] = 1;
        memcpy(c->cfg + o + 4, b + p, l); o += 4 + l;
        if (!have_sps && sps_gate_dims(b + p, (int)l, &w, &h) == 0) have_sps = 1;
        p += l;
    }
    if (p + 1 > n) return AV_EPARSE;
    npps = b[p++];
    for (i = 0; i < npps; i++) {
        size_t l;
        if (p + 2 > n) return AV_EPARSE;
        l = be_n(b + p, 2); p += 2;
        if (p + l > n) return AV_EPARSE;
        if (o + 4 + l > (size_t)AV_CFG_CAP) return AV_ESPACE;
        c->cfg[o] = 0; c->cfg[o + 1] = 0; c->cfg[o + 2] = 0; c->cfg[o + 3] = 1;
        memcpy(c->cfg + o + 4, b + p, l); o += 4 + l; p += l;
    }
    if (!have_sps) return AV_EPARSE;
    c->cfg_len = (int)o;
    c->configured = 1;
    c->armed = 1;   /* a fresh config means wait for the next IDR */
    return c->sink.configure(c->sink.user, AV_CODEC_H264, w, h, c->cfg, c->cfg_len);
}

/* walk AVCC length-framed NALs; set *idr if any NAL is type 5 (IDR slice).
 * returns 0 if the frame is exactly consumed, else AV_EPARSE. */
static int scan_avcc(const uint8_t *p, size_t n, int ls, int *idr)
{
    size_t i = 0;
    *idr = 0;
    while (i + (size_t)ls <= n) {
        size_t l = be_n(p + i, ls);
        i += (size_t)ls;
        if (l == 0 || i + l > n) return AV_EPARSE;
        if ((p[i] & 0x1f) == 5) *idr = 1;
        i += l;
    }
    return (i == n) ? 0 : AV_EPARSE;
}

static int on_frame(struct cp_video *c, const uint8_t *b, size_t n)
{
    const uint8_t *fr; size_t frn, i, o; int idr, rc;

    if (!c->configured) return AV_OK;        /* no config yet: drop quietly */

    if (c->decrypt) {
        int pl;
        if (grow(&c->pt, &c->pt_cap, n ? n : 1)) return AV_ENOMEM;
        pl = c->decrypt(c->decrypt_user, b, (int)n, c->pt, (int)c->pt_cap);
        if (pl < 0) { c->armed = 1; c->kf_req = 1; return AV_OK; }
        fr = c->pt; frn = (size_t)pl;
    } else {
        fr = b; frn = n;
    }

    if (scan_avcc(fr, frn, c->length_size, &idr) != 0) {
        c->armed = 1; c->kf_req = 1; return AV_OK;   /* junk frame: recover */
    }
    if (c->armed && !idr) return AV_OK;      /* keyframe gate: drop P until IDR */

    o = 0;
    if (idr) {   /* repeat SPS/PPS before the IDR */
        if (grow(&c->au, &c->au_cap, (size_t)c->cfg_len)) return AV_ENOMEM;
        memcpy(c->au, c->cfg, (size_t)c->cfg_len);
        o = (size_t)c->cfg_len;
    }
    i = 0;
    while (i + (size_t)c->length_size <= frn) {
        size_t l = be_n(fr + i, c->length_size);
        i += (size_t)c->length_size;
        if (au_put_nal(c, &o, fr + i, l)) return AV_ENOMEM;
        i += l;
    }

    rc = c->sink.feed(c->sink.user, c->au, (int)o, idr);
    if (idr && rc >= 0) c->armed = 0;
    if (rc < 0) { c->armed = 1; c->kf_req = 1; }   /* decoder wants a keyframe */
    return AV_OK;
}

int cp_video_feed(struct cp_video *c, const uint8_t *data, size_t len)
{
    if (!c) return AV_EPARSE;
    if (len) {
        if (grow(&c->in, &c->in_cap, c->in_len + len)) return AV_ENOMEM;
        memcpy(c->in + c->in_len, data, len);
        c->in_len += len;
    }
    for (;;) {
        uint32_t blen, op; size_t msg; int rc;
        if (c->in_len < AV_HDR) break;
        blen = le32(c->in + AV_OFF_BODYLEN);
        if (blen > AV_MAX_MSG) { c->in_len = 0; return AV_EPARSE; }
        msg = AV_HDR + blen;
        if (c->in_len < msg) break;          /* wait for the rest of the body */
        op = le32(c->in + AV_OFF_OPCODE);
        if (op == AV_OP_CONFIG)      rc = on_config(c, c->in + AV_HDR, blen);
        else if (op == AV_OP_FRAME)  rc = on_frame(c, c->in + AV_HDR, blen);
        else                         rc = AV_OK;   /* keepalive / unknown */
        memmove(c->in, c->in + msg, c->in_len - msg);
        c->in_len -= msg;
        if (rc < 0) return rc;
    }
    return AV_OK;
}
