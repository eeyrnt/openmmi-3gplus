/* SPDX-License-Identifier: GPL-3.0-only
 * Host self-test for sps_gate. Uses its OWN independent bit reader/writer to
 * build the High SPS input and to validate the Baseline output, so the test does
 * not lean on sps_gate's internals — only its public API. */
#include "sps_gate.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

/* ---- independent RBSP bit writer ---- */
typedef struct { uint8_t b[256]; int bit; } TW;
static void tw1(TW *w, int v) { if (v & 1) w->b[w->bit >> 3] |= (uint8_t)(0x80u >> (w->bit & 7)); w->bit++; }
static void tw_u(TW *w, unsigned v, int n) { int i; for (i = 0; i < n; i++) tw1(w, (v >> (n - 1 - i)) & 1u); }
static void tw_ue(TW *w, unsigned v) { unsigned c = v + 1u; int n = 0, i; unsigned t = c; while (t > 1u) { t >>= 1; n++; } for (i = 0; i < n; i++) tw1(w, 0); tw_u(w, c, n + 1); }
/* escape RBSP->NAL, prepend header, return nal len */
static int tw_nal(TW *w, uint8_t hdr, uint8_t *out)
{
    int rlen, o = 0, i, z = 0;
    tw1(w, 1); while (w->bit & 7) tw1(w, 0);   /* rbsp trailing */
    rlen = w->bit >> 3;
    out[o++] = hdr;
    for (i = 0; i < rlen; i++) {
        uint8_t x = w->b[i];
        if (z >= 2 && x <= 0x03) { out[o++] = 0x03; z = 0; }
        out[o++] = x; z = (x == 0) ? z + 1 : 0;
    }
    return o;
}

/* ---- independent RBSP bit reader ---- */
typedef struct { uint8_t b[256]; int nbits, pos, err; } TR;
static void tr_from_nal(TR *r, const uint8_t *nal, int len)
{
    int i = 1, o = 0, z = 0;
    memset(r, 0, sizeof *r);
    for (; i < len; i++) { uint8_t x = nal[i]; if (z >= 2 && x == 0x03) { z = 0; continue; } r->b[o++] = x; z = (x == 0) ? z + 1 : 0; }
    r->nbits = o << 3;
}
static unsigned tr1(TR *r) { unsigned v; if (r->pos >= r->nbits) { r->err = 1; return 0; } v = (r->b[r->pos >> 3] >> (7 - (r->pos & 7))) & 1u; r->pos++; return v; }
static unsigned tr_u(TR *r, int n) { unsigned v = 0; int i; for (i = 0; i < n; i++) v = (v << 1) | tr1(r); return v; }
static unsigned tr_ue(TR *r) { int z = 0; unsigned s; while (!tr1(r)) { if (r->err || ++z > 31) { r->err = 1; return 0; } } if (!z) return 0; s = tr_u(r, z); return ((1u << z) - 1u) + s; }

/* Build a High (or Baseline) SPS NAL. high=1 adds the 4:2:0/8-bit High block. */
static int build_sps(uint8_t *out, int profile, int level, int sps_id,
                     int wmb_m1, int hmb_m1, int maxref, int frame_mbs_only, int high)
{
    TW w; memset(&w, 0, sizeof w);
    tw_u(&w, (unsigned)profile, 8);
    tw_u(&w, 0, 8);                 /* constraint flags */
    tw_u(&w, (unsigned)level, 8);
    tw_ue(&w, (unsigned)sps_id);
    if (high) { tw_ue(&w, 1); tw_ue(&w, 0); tw_ue(&w, 0); tw1(&w, 0); tw1(&w, 0); } /* chroma1, bd0, bd0, qp0, no scaling */
    tw_ue(&w, 0);                   /* log2_max_frame_num_minus4 */
    tw_ue(&w, 0);                   /* pic_order_cnt_type = 0 */
    tw_ue(&w, 2);                   /* log2_max_pic_order_cnt_lsb_minus4 */
    tw_ue(&w, (unsigned)maxref);
    tw1(&w, 0);                     /* gaps */
    tw_ue(&w, (unsigned)wmb_m1);
    tw_ue(&w, (unsigned)hmb_m1);
    tw1(&w, frame_mbs_only & 1);
    if (!(frame_mbs_only & 1)) tw1(&w, 0); /* mb_adaptive_frame_field */
    tw1(&w, 1);                     /* direct_8x8_inference */
    tw1(&w, 0);                     /* frame_cropping = 0 */
    tw1(&w, 0);                     /* vui_parameters_present = 0 */
    return tw_nal(&w, 0x67, out);
}

int main(void)
{
    uint8_t high[256], base[256], base2[64];
    const uint8_t *real;
    int hlen, blen, rc;
    TR r;

    sps_gate_reset();

    /* ---- 1. High 800x480 -> Baseline, geometry preserved, level capped ---- */
    hlen = build_sps(high, 100, 31, 0, 49, 29, 3, 1, 1);   /* 50x30 MBs = 800x480 */
    blen = sps_gate_rewrite(high, hlen, base, (int)sizeof base);
    CHECK(blen > 0, "rewrite High returns a NAL");
    if (blen > 0) {
        unsigned profile, level, id, log2fnm, poc, log2poc, maxref, gaps, wmb, hmb, fmo, d8, crop, vui, stop;
        tr_from_nal(&r, base, blen);
        profile = tr_u(&r, 8); tr_u(&r, 8); level = tr_u(&r, 8);
        id = tr_ue(&r); log2fnm = tr_ue(&r); poc = tr_ue(&r); log2poc = tr_ue(&r);
        maxref = tr_ue(&r); gaps = tr1(&r); wmb = tr_ue(&r); hmb = tr_ue(&r);
        fmo = tr1(&r); d8 = tr1(&r); crop = tr1(&r); vui = tr1(&r); stop = tr1(&r);
        CHECK(profile == 66, "output profile_idc == 66 (Baseline)");
        CHECK(level == 30, "output level_idc capped to 30");
        CHECK(id == 0, "sps_id preserved");
        CHECK(log2fnm == 0 && poc == 0 && log2poc == 2, "poc/frame_num fields preserved");
        CHECK(maxref == 3 && gaps == 0, "max_num_ref_frames preserved");
        CHECK(wmb == 49 && hmb == 29, "geometry (width/height in MBs) preserved");
        CHECK(fmo == 1 && d8 == 1 && crop == 0 && vui == 0, "flags preserved, vui dropped");
        CHECK(stop == 1, "rbsp_stop_one_bit present");
        CHECK(!r.err && (r.nbits - r.pos) < 8, "output ends cleanly at the trailing byte");
        { int rem_ok = 1; while (r.pos < r.nbits) if (tr1(&r)) rem_ok = 0; CHECK(rem_ok, "trailing padding is all zero"); }
    }

    /* ---- 2. original High SPS stashed byte-identical, keyed by sps_id ---- */
    rc = sps_gate_id(base, blen);
    CHECK(rc == 0, "sps_gate_id reads sps_id from the Baseline output");
    rc = sps_gate_real(0, &real);
    CHECK(rc == hlen && memcmp(real, high, (size_t)hlen) == 0, "real SPS stashed byte-identical");

    /* ---- 3. a second id stashes separately ---- */
    { uint8_t h2[256]; int h2len = build_sps(h2, 100, 30, 1, 39, 29, 2, 1, 1); /* 640x480, id 1 */
      uint8_t b2[256]; int b2len = sps_gate_rewrite(h2, h2len, b2, (int)sizeof b2);
      const uint8_t *r1; int rl1;
      CHECK(b2len > 0, "rewrite second SPS");
      rl1 = sps_gate_real(1, &r1);
      CHECK(rl1 == h2len && memcmp(r1, h2, (size_t)h2len) == 0, "id 1 stashed separately");
      CHECK(sps_gate_real(0, &real) == hlen, "id 0 still intact after id 1"); }

    /* ---- 4. Baseline passthrough: profile kept 66, level<=30 kept ---- */
    { uint8_t bp[256], ob[256]; int bplen = build_sps(bp, 66, 20, 7, 49, 29, 2, 1, 0);
      int olen = sps_gate_rewrite(bp, bplen, ob, (int)sizeof ob);
      CHECK(olen > 0, "rewrite Baseline passthrough");
      if (olen > 0) { tr_from_nal(&r, ob, olen);
        CHECK(tr_u(&r, 8) == 66, "passthrough profile 66");
        tr_u(&r, 8); CHECK(tr_u(&r, 8) == 20, "passthrough keeps level 20 (<=30)"); } }

    /* ---- 5. interlaced (frame_mbs_only=0) refused, nothing stashed ---- */
    { uint8_t il[256], ob[256]; int illen = build_sps(il, 100, 30, 9, 49, 59, 3, 0, 1);
      rc = sps_gate_rewrite(il, illen, ob, (int)sizeof ob);
      CHECK(rc == SPS_GATE_EUNSUP, "interlaced refused with EUNSUP");
      CHECK(sps_gate_real(9, &real) == SPS_GATE_ENONE, "nothing stashed on refusal"); }

    /* ---- 6. output buffer too small -> ESPACE ---- */
    rc = sps_gate_rewrite(high, hlen, base2, 4);
    CHECK(rc == SPS_GATE_ESPACE, "tiny out buffer -> ESPACE");

    /* ---- 7. non-SPS NAL rejected ---- */
    { uint8_t pps[4] = { 0x68, 0xee, 0x3c, 0x80 };
      CHECK(sps_gate_id(pps, 4) == SPS_GATE_EPARSE, "non-SPS NAL rejected by id");
      CHECK(sps_gate_rewrite(pps, 4, base, (int)sizeof base) == SPS_GATE_EPARSE, "non-SPS NAL rejected by rewrite"); }

    if (fails) { printf("sps_gate: %d check(s) FAILED\n", fails); return 1; }
    printf("sps_gate self-test OK\n");
    return 0;
}
