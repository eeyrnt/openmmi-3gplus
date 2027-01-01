/* SPDX-License-Identifier: GPL-3.0-only
 * sps_gate — see sps_gate.h. Self-contained; Exp-Golomb and SPS field order
 * mirror the validated c64avc parser, writer is new. */
#include "sps_gate.h"
#include <string.h>

/* ---------------- stash (original SPS NAL, keyed by sps_id) ---------------- */
static uint8_t g_nal[SPS_GATE_MAX_SPS][SPS_GATE_MAX_NAL];
static int     g_len[SPS_GATE_MAX_SPS]; /* 0 = empty */

void sps_gate_reset(void) { memset(g_len, 0, sizeof g_len); }

int sps_gate_real(int id, const uint8_t **nal)
{
    if (id < 0 || id >= SPS_GATE_MAX_SPS || g_len[id] <= 0) return SPS_GATE_ENONE;
    if (nal) *nal = g_nal[id];
    return g_len[id];
}

/* ---------------- NAL <-> RBSP ---------------- */
static int nal_to_rbsp(const uint8_t *nal, int nal_len, uint8_t *rbsp, int cap)
{
    int i = 1, o = 0, z = 0;              /* i=1: skip the NAL header byte */
    for (; i < nal_len; i++) {
        uint8_t b = nal[i];
        if (z >= 2 && b == 0x03) { z = 0; continue; } /* emulation_prevention_three_byte */
        if (o >= cap) return SPS_GATE_ESPACE;
        rbsp[o++] = b;
        z = (b == 0) ? z + 1 : 0;
    }
    return o;
}
static int rbsp_to_nal(uint8_t hdr, const uint8_t *rbsp, int rlen, uint8_t *out, int cap)
{
    int o = 0, i, z = 0;
    if (cap < 1) return SPS_GATE_ESPACE;
    out[o++] = hdr;
    for (i = 0; i < rlen; i++) {
        uint8_t b = rbsp[i];
        if (z >= 2 && b <= 0x03) {        /* must insert 0x03 before 00/01/02/03 */
            if (o >= cap) return SPS_GATE_ESPACE;
            out[o++] = 0x03; z = 0;
        }
        if (o >= cap) return SPS_GATE_ESPACE;
        out[o++] = b;
        z = (b == 0) ? z + 1 : 0;
    }
    return o;
}

/* ---------------- bit reader (over RBSP), mirrors c64avc ---------------- */
typedef struct { const uint8_t *b; uint32_t nbits, pos; int err; } rd_t;
static void rd_init(rd_t *r, const uint8_t *b, uint32_t len) { r->b = b; r->nbits = len << 3; r->pos = 0; r->err = 0; }
static uint32_t rd1(rd_t *r)
{
    uint32_t v;
    if (r->pos >= r->nbits) { r->err = 1; return 0u; }
    v = (uint32_t)((r->b[r->pos >> 3] >> (7u - (r->pos & 7u))) & 1u);
    r->pos++;
    return v;
}
static uint32_t rd_u(rd_t *r, uint32_t n)
{
    uint32_t v = 0u, i;
    if (n == 0u) return 0u;
    if (n > 32u || r->pos + n > r->nbits) { r->err = 1; r->pos = r->nbits; return 0u; }
    for (i = 0u; i < n; i++) v = (v << 1) | rd1(r);
    return v;
}
static uint32_t rd_ue(rd_t *r)
{
    uint32_t z = 0u, s;
    for (;;) {
        if (r->pos >= r->nbits) { r->err = 1; return 0u; }
        if (rd1(r)) break;
        if (++z > 31u) { r->err = 1; return 0u; }
    }
    if (z == 0u) return 0u;
    if (z == 31u) { s = rd_u(r, 31u); return r->err ? 0u : 0x7fffffffu + s; }
    s = rd_u(r, z);
    return r->err ? 0u : ((1u << z) - 1u) + s;
}
static int32_t rd_se(rd_t *r)
{
    uint32_t k = rd_ue(r);
    if (r->err || k == 0u) return 0;
    if (k & 1u) return (int32_t)(((k - 1u) >> 1) + 1u);
    return -(int32_t)(k >> 1);
}
/* skip a scaling list (Clause 7.3.2.1.1.1) without storing it */
static void skip_scaling_list(rd_t *r, uint32_t size)
{
    int32_t last = 8, next = 8; uint32_t j;
    for (j = 0u; j < size; j++) {
        if (next != 0) {
            int32_t d = rd_se(r);
            if (r->err) return;
            next = (last + d + 256) & 255;
            if (j == 0u && next == 0) return; /* use_default: list ends */
        }
        last = (next == 0) ? last : next;
    }
}
static void skip_scaling_matrices(rd_t *r, int n8x8)
{
    int i;
    for (i = 0; i < 6; i++) { if (rd1(r)) skip_scaling_list(r, 16u); if (r->err) return; }
    for (i = 0; i < n8x8; i++) { if (rd1(r)) skip_scaling_list(r, 64u); if (r->err) return; }
}

/* ---------------- bit writer (produces RBSP), new ---------------- */
typedef struct { uint8_t *b; int cap, bitpos, err; } wr_t;
static void wr_init(wr_t *w, uint8_t *b, int cap) { w->b = b; w->cap = cap; w->bitpos = 0; w->err = 0; memset(b, 0, (size_t)cap); }
static void wr1(wr_t *w, uint32_t bit)
{
    int byte = w->bitpos >> 3;
    if (byte >= w->cap) { w->err = 1; return; }
    if (bit & 1u) w->b[byte] |= (uint8_t)(0x80u >> (w->bitpos & 7));
    w->bitpos++;
}
static void wr_u(wr_t *w, uint32_t v, uint32_t n) { uint32_t i; for (i = 0u; i < n; i++) wr1(w, (v >> (n - 1u - i)) & 1u); }
static void wr_ue(wr_t *w, uint32_t v)
{
    uint32_t code = v + 1u, n = 0u, t = code, i;
    while (t > 1u) { t >>= 1; n++; }        /* n = floor(log2(code)) leading zeros */
    for (i = 0u; i < n; i++) wr1(w, 0u);
    wr_u(w, code, n + 1u);                  /* leading 1 + n info bits */
}
static void wr_se(wr_t *w, int32_t v)
{
    uint32_t k = (v <= 0) ? (uint32_t)(-2 * v) : (uint32_t)(2 * v - 1);
    wr_ue(w, k);
}

/* ---------------- public ---------------- */
int sps_gate_id(const uint8_t *nal, int nal_len)
{
    uint8_t rbsp[SPS_GATE_MAX_NAL];
    rd_t r; uint32_t id; int rlen;
    if (!nal || nal_len < 4) return SPS_GATE_EPARSE;
    if ((nal[0] & 0x1f) != 7) return SPS_GATE_EPARSE;
    rlen = nal_to_rbsp(nal, nal_len, rbsp, (int)sizeof rbsp);
    if (rlen <= 0) return rlen;
    rd_init(&r, rbsp, (uint32_t)rlen);
    rd_u(&r, 8u); rd_u(&r, 8u); rd_u(&r, 8u);  /* profile, constraints, level */
    id = rd_ue(&r);
    if (r.err || id >= SPS_GATE_MAX_SPS) return SPS_GATE_EPARSE;
    return (int)id;
}

int sps_gate_rewrite(const uint8_t *nal, int nal_len, uint8_t *out, int out_cap)
{
    uint8_t rbsp[SPS_GATE_MAX_NAL], ob[SPS_GATE_MAX_NAL];
    rd_t r; wr_t w;
    uint8_t hdr;
    uint32_t profile, level, sps_id, log2fnm, poc, log2poc = 0u, daz = 0u, npoc = 0u;
    uint32_t maxref, gaps, wmb, hmb, fmo, d8, crop, cl = 0u, cr = 0u, ct = 0u, cb = 0u, i;
    int32_t onr = 0, otb = 0, poff[256];
    int rlen, orlen, on;

    if (!nal || !out || nal_len < 4 || out_cap <= 0) return SPS_GATE_EPARSE;
    hdr = nal[0];
    if ((hdr & 0x1f) != 7) return SPS_GATE_EPARSE;

    rlen = nal_to_rbsp(nal, nal_len, rbsp, (int)sizeof rbsp);
    if (rlen <= 0) return rlen;
    rd_init(&r, rbsp, (uint32_t)rlen);

    profile = rd_u(&r, 8u); rd_u(&r, 8u); level = rd_u(&r, 8u);
    sps_id = rd_ue(&r);
    if (r.err || sps_id >= SPS_GATE_MAX_SPS) return SPS_GATE_EPARSE;

    if (profile == 100u || profile == 110u || profile == 122u || profile == 244u) {
        uint32_t cf = rd_ue(&r);
        if (cf == 3u) rd1(&r);          /* separate_colour_plane_flag */
        rd_ue(&r); rd_ue(&r); rd1(&r);  /* bit_depth_luma, bit_depth_chroma, qpprime */
        if (rd1(&r)) skip_scaling_matrices(&r, (cf == 3u) ? 6 : 2); /* seq_scaling_matrix */
        if (r.err) return SPS_GATE_EPARSE;
    }

    log2fnm = rd_ue(&r);
    poc = rd_ue(&r);
    if (poc == 0u) {
        log2poc = rd_ue(&r);
    } else if (poc == 1u) {
        daz = rd1(&r); onr = rd_se(&r); otb = rd_se(&r); npoc = rd_ue(&r);
        if (r.err || npoc > 255u) return SPS_GATE_EPARSE;
        for (i = 0u; i < npoc; i++) poff[i] = rd_se(&r);
    } else if (poc != 2u) {
        return SPS_GATE_EPARSE;
    }
    maxref = rd_ue(&r);
    gaps = rd1(&r);
    wmb = rd_ue(&r);
    hmb = rd_ue(&r);
    fmo = rd1(&r);
    if (r.err) return SPS_GATE_EPARSE;
    if (fmo != 1u) return SPS_GATE_EUNSUP;   /* interlaced: we don't re-encode */
    d8 = rd1(&r);
    crop = rd1(&r);
    if (crop) { cl = rd_ue(&r); cr = rd_ue(&r); ct = rd_ue(&r); cb = rd_ue(&r); }
    if (r.err) return SPS_GATE_EPARSE;
    /* vui is not needed: the real decoder uses the stashed original SPS. */

    /* ---- emit a Baseline (profile 66, level<=30) SPS with the same geometry --- */
    wr_init(&w, ob, (int)sizeof ob);
    wr_u(&w, 66u, 8u);
    wr_u(&w, 0u, 8u);                       /* constraint flags + reserved_zero_2bits */
    wr_u(&w, level <= 30u ? level : 30u, 8u);
    wr_ue(&w, sps_id);
    wr_ue(&w, log2fnm);
    wr_ue(&w, poc);
    if (poc == 0u) {
        wr_ue(&w, log2poc);
    } else if (poc == 1u) {
        wr1(&w, daz); wr_se(&w, onr); wr_se(&w, otb); wr_ue(&w, npoc);
        for (i = 0u; i < npoc; i++) wr_se(&w, poff[i]);
    }
    wr_ue(&w, maxref);
    wr1(&w, gaps);
    wr_ue(&w, wmb);
    wr_ue(&w, hmb);
    wr1(&w, 1u);                            /* frame_mbs_only_flag */
    wr1(&w, d8);
    wr1(&w, crop);
    if (crop) { wr_ue(&w, cl); wr_ue(&w, cr); wr_ue(&w, ct); wr_ue(&w, cb); }
    wr1(&w, 0u);                            /* vui_parameters_present_flag = 0 */
    wr1(&w, 1u);                            /* rbsp_stop_one_bit */
    while (w.bitpos & 7) wr1(&w, 0u);       /* rbsp_alignment_zero_bit */
    if (w.err) return SPS_GATE_ESPACE;
    orlen = w.bitpos >> 3;

    on = rbsp_to_nal(hdr, ob, orlen, out, out_cap);
    if (on < 0) return on;

    /* stash the ORIGINAL only after a clean rewrite */
    if (nal_len > SPS_GATE_MAX_NAL) return SPS_GATE_ESPACE;
    memcpy(g_nal[sps_id], nal, (size_t)nal_len);
    g_len[sps_id] = nal_len;
    return on;
}
/* ponytail: level_idc is emitted as min(real,30) to clear the factory gate
 * (it rejects >L3). For an 800x480 screen (1500 MBs) L3 is genuinely conformant;
 * if a future stream exceeds L3's MB/DPB limits the gate likely still passes
 * (numeric check only) but the factory DPB sizing from L3 could under-allocate —
 * our decoder uses the real SPS, so only factory buffering is at risk. Revisit
 * if a >L3 resolution is ever negotiated. */

/* ---------------- geometry (shares the reader above) ---------------- */
int sps_gate_dims(const uint8_t *nal, int nal_len, int *width, int *height)
{
    uint8_t rbsp[SPS_GATE_MAX_NAL];
    rd_t r; int rlen;
    uint32_t profile, cf = 1u, csp = 0u, poc, npoc = 0u, i;
    uint32_t wmb, hmb, fmo, crop, cl = 0u, cr = 0u, ct = 0u, cb = 0u;
    int cat, subW, subH, cropX, cropY, w, h;

    if (!nal || nal_len < 4) return SPS_GATE_EPARSE;
    if ((nal[0] & 0x1f) != 7) return SPS_GATE_EPARSE;
    rlen = nal_to_rbsp(nal, nal_len, rbsp, (int)sizeof rbsp);
    if (rlen <= 0) return rlen;
    rd_init(&r, rbsp, (uint32_t)rlen);

    profile = rd_u(&r, 8u); rd_u(&r, 8u); rd_u(&r, 8u);
    rd_ue(&r);                               /* sps_id */
    if (profile == 100u || profile == 110u || profile == 122u || profile == 244u) {
        cf = rd_ue(&r);
        if (cf == 3u) csp = rd1(&r);
        rd_ue(&r); rd_ue(&r); rd1(&r);       /* bit_depth_luma/chroma, qpprime */
        if (rd1(&r)) skip_scaling_matrices(&r, (cf == 3u) ? 6 : 2);
    }
    rd_ue(&r);                               /* log2_max_frame_num_minus4 */
    poc = rd_ue(&r);
    if (poc == 0u) {
        rd_ue(&r);
    } else if (poc == 1u) {
        rd1(&r); rd_se(&r); rd_se(&r); npoc = rd_ue(&r);
        if (r.err || npoc > 255u) return SPS_GATE_EPARSE;
        for (i = 0u; i < npoc; i++) rd_se(&r);
    } else if (poc != 2u) {
        return SPS_GATE_EPARSE;
    }
    rd_ue(&r);                               /* max_num_ref_frames */
    rd1(&r);                                 /* gaps_in_frame_num_value_allowed */
    wmb = rd_ue(&r);                          /* pic_width_in_mbs_minus1 */
    hmb = rd_ue(&r);                          /* pic_height_in_map_units_minus1 */
    fmo = rd1(&r);                            /* frame_mbs_only_flag */
    if (!fmo) rd1(&r);                        /* mb_adaptive_frame_field_flag */
    rd1(&r);                                 /* direct_8x8_inference_flag */
    crop = rd1(&r);                           /* frame_cropping_flag */
    if (crop) { cl = rd_ue(&r); cr = rd_ue(&r); ct = rd_ue(&r); cb = rd_ue(&r); }
    if (r.err) return SPS_GATE_EPARSE;

    cat = csp ? 0 : (int)cf;                 /* ChromaArrayType */
    if (cat == 1) { subW = 2; subH = 2; }    /* 4:2:0 */
    else if (cat == 2) { subW = 2; subH = 1; } /* 4:2:2 */
    else { subW = 1; subH = 1; }             /* 0 (mono/separate) or 3 (4:4:4) */
    cropX = (cat == 0) ? 1 : subW;
    cropY = ((cat == 0) ? 1 : subH) * (2 - (int)fmo);
    w = (int)(wmb + 1u) * 16 - cropX * (int)(cl + cr);
    h = (int)((2u - fmo) * (hmb + 1u)) * 16 - cropY * (int)(ct + cb);
    if (w <= 0 || h <= 0) return SPS_GATE_EPARSE;
    if (width)  *width  = w;
    if (height) *height = h;
    return 0;
}
